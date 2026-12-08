#include "state_machine.h"
#include "netif.h"
#include "utils.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint64_t clock_ms;
static bool carrier;
static bool backend_init_fails;
static bool status_query_fails;
static bool status_online;
static unsigned int starts;
static unsigned int polls;
static unsigned int stops;
static unsigned int requests;
static auth_backend_event_t next_auth_event;

bool netif_is_link_up(const char *device)
{
	return carrier && strcmp(device, "eth9") == 0;
}

int netif_resolve_device(const char *interface, const char *netifd_device,
			 char *device, size_t size)
{
	assert(strcmp(interface, "wan") == 0);
	if (netifd_device == NULL)
		return -1;
	return safe_strcpy(device, size, netifd_device);
}

bool dhcp_client_is_busy(const dhcp_client_t *client)
{
	return client->child > 0;
}

int dhcp_client_query(dhcp_client_t *client, const char *interface, uint64_t now_ms)
{
	assert(strcmp(interface, "wan") == 0 && now_ms == clock_ms);
	assert(!dhcp_client_is_busy(client));
	client->action = false;
	client->child = 1;
	return 0;
}

int dhcp_client_request(dhcp_client_t *client, const char *interface, uint64_t now_ms)
{
	assert(strcmp(interface, "wan") == 0 && now_ms == clock_ms);
	assert(!dhcp_client_is_busy(client));
	assert(client->status_valid);
	client->action = true;
	client->child = 1;
	requests++;
	return 0;
}

dhcp_event_t dhcp_client_poll(dhcp_client_t *client, uint64_t now_ms)
{
	assert(now_ms == clock_ms);
	if (!dhcp_client_is_busy(client))
		return DHCP_NO_EVENT;

	client->child = 0;
	if (client->action)
		return DHCP_ACTION_READY;

	client->status_valid = !status_query_fails;
	if (!client->status_valid)
		return DHCP_STATUS_ERROR;

	(void)safe_strcpy(client->status.device, sizeof(client->status.device), "eth9");
	client->status.up = status_online;
	client->status.has_ipv4 = status_online;
	client->status.has_default_route = status_online;
	return DHCP_STATUS_READY;
}

bool dhcp_is_online(const dhcp_status_t *status)
{
	return status->up && status->has_ipv4 && status->has_default_route;
}

void dhcp_client_cancel(dhcp_client_t *client)
{
	client->child = 0;
}

static int backend_init(auth_backend_t *backend, const auth_backend_init_args_t *args)
{
	assert(strcmp(args->config->device, "eth9") == 0);
	(void)backend;
	return backend_init_fails ? -1 : 0;
}

static int backend_start(auth_backend_t *backend)
{
	(void)backend;
	starts++;
	return 0;
}

static auth_backend_event_t backend_tick(auth_backend_t *backend, uint64_t now_ms)
{
	auth_backend_event_t event = next_auth_event;

	(void)backend;
	assert(now_ms == clock_ms);
	next_auth_event = AUTH_BACKEND_EVENT_NONE;
	polls++;
	return event;
}

static void backend_stop(auth_backend_t *backend)
{
	(void)backend;
	stops++;
}

static auth_backend_t backend = {
	.init = backend_init,
	.start = backend_start,
	.tick = backend_tick,
	.stop = backend_stop,
};

static config_t cfg;
static state_machine_t sm;

static void tick_at(uint64_t now)
{
	clock_ms = now;
	assert(state_machine_tick(&sm, now) == 0);
}

static void tick_after(uint64_t elapsed)
{
	tick_at(clock_ms + elapsed);
}

static void setup(bool forever, bool use_dhcp)
{
	state_machine_deps_t deps = { .config = &cfg, .backend = &backend };

	clock_ms = now_msec();
	carrier = true;
	backend_init_fails = false;
	status_online = false;
	status_query_fails = false;
	next_auth_event = AUTH_BACKEND_EVENT_NONE;
	starts = 0;
	polls = 0;
	stops = 0;
	requests = 0;

	cfg = (config_t) {
		.interface = "wan",
		.auth_timeout_sec = 30,
		.dhcp_after_success = use_dhcp,
		.dhcp_timeout_sec = 3,
		.healthcheck_enable = true,
		.online_check_interval_sec = 1,
		.reauth_enable = true,
		.retry_policy = { .initial_delay_sec = 3, .max_delay_sec = 7, .forever = forever },
	};
	state_machine_init(&sm, &deps);
	assert(state_machine_dispatch(&sm, SM_EVENT_START) == 0);
	tick_after(0);
	assert(sm.state == STATE_WAIT_LINK);
}

static void begin_attempt(void)
{
	tick_after(250);
	assert(sm.state == STATE_PREPARE_INTERFACE);
	assert(strcmp(sm.device, "eth9") == 0);
	tick_after(250);
}

static void complete_eap(void)
{
	assert(sm.state == STATE_AUTHENTICATING);
	next_auth_event = AUTH_BACKEND_EVENT_SUCCESS;
	tick_after(250);
	assert(sm.state == STATE_AUTH_SUCCESS);
	tick_after(250);
}

static void test_backoff(void)
{
	setup(true, false);
	begin_attempt();
	next_auth_event = AUTH_BACKEND_EVENT_FAILURE;
	tick_after(250);
	assert(sm.state == STATE_AUTH_FAILED && sm.retry_count == 1);
	assert(sm.retry_after_ms - clock_ms == 3000);

	tick_at(sm.retry_after_ms);
	backend_init_fails = true;
	begin_attempt();
	assert(sm.state == STATE_AUTH_FAILED && sm.retry_count == 2);
	assert(sm.retry_after_ms - clock_ms == 6000);

	tick_at(sm.retry_after_ms);
	begin_attempt();
	assert(sm.state == STATE_AUTH_FAILED && sm.retry_count == 3);
	assert(sm.retry_after_ms - clock_ms == 7000);

	tick_at(sm.retry_after_ms);
	backend_init_fails = false;
	begin_attempt();
	complete_eap();
	assert(sm.state == STATE_ONLINE && sm.retry_count == 0);
	state_machine_stop(&sm);
}

static void test_single_attempt(void)
{
	setup(false, false);
	begin_attempt();
	next_auth_event = AUTH_BACKEND_EVENT_FAILURE;
	tick_after(250);
	assert(sm.state == STATE_FAILED && starts == 1 && stops == 1);
	assert(!state_machine_is_stopped(&sm));

	tick_after(300000);
	assert(sm.state == STATE_FAILED && starts == 1);
	state_machine_stop(&sm);
	assert(state_machine_is_stopped(&sm));
	assert(stops == 1);
}

static void test_auth_during_dhcp(void)
{
	unsigned int polls_before;

	setup(true, true);
	begin_attempt();
	complete_eap();
	assert(sm.state == STATE_DHCP_RENEWING);

	polls_before = polls;
	tick_after(250);
	assert(sm.state == STATE_DHCP_RENEWING && polls == polls_before + 1);
	next_auth_event = AUTH_BACKEND_EVENT_TIMEOUT;
	tick_after(250);
	assert(sm.state == STATE_RECOVERING);
	assert(strcmp(sm.last_error, "AUTH_TIMEOUT") == 0);
	assert(!dhcp_client_is_busy(&sm.dhcp));

	tick_at(sm.retry_after_ms);
	begin_attempt();
	complete_eap();
	carrier = false;
	tick_after(250);
	assert(sm.state == STATE_RECOVERING);
	assert(strcmp(sm.last_error, "LINK_DOWN") == 0);
	assert(sm.retry_count == 2 && sm.retry_after_ms - clock_ms == 6000);
	state_machine_stop(&sm);
}

static void test_fresh_dhcp_status(void)
{
	setup(true, true);
	status_online = true;
	begin_attempt();
	complete_eap();
	assert(sm.state == STATE_DHCP_RENEWING && requests == 0 && sm.dhcp.status_valid);
	tick_after(250); /* post-authentication status query */
	assert(sm.state == STATE_DHCP_RENEWING && requests == 0);
	tick_after(250); /* start the DHCP request */
	assert(sm.state == STATE_DHCP_RENEWING && requests == 1);
	tick_after(250); /* DHCP request returns, then start a fresh query */
	assert(sm.state == STATE_DHCP_RENEWING && requests == 1);
	tick_after(250);
	assert(sm.state == STATE_ONLINE && sm.retry_count == 0);

	/* One bad sample and one status error do not add up to a disconnect. */
	status_online = false;
	tick_after(1000);
	tick_after(250);
	assert(sm.state == STATE_ONLINE && sm.health_failures == 1);

	status_query_fails = true;
	tick_after(1000);
	tick_after(250);
	assert(sm.state == STATE_ONLINE && sm.health_failures == 0);
	status_query_fails = false;
	for (unsigned int i = 0; i < 3; i++) {
		tick_after(1000);
		tick_after(250);
	}
	assert(sm.state == STATE_RECOVERING);
	assert(strcmp(sm.last_error, "HEALTH_FAILED") == 0);
	state_machine_stop(&sm);
}

int main(void)
{
	test_backoff();
	test_single_attempt();
	test_auth_during_dhcp();
	test_fresh_dhcp_status();
	puts("state machine tests passed");
	return 0;
}
