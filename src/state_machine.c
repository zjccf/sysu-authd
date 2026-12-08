#include "state_machine.h"

#include "log.h"
#include "netif.h"
#include "utils.h"
#include "watchdog.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define LINK_SAMPLE_MS 250U
#define STATUS_SAMPLE_MS 5000U
#define DHCP_SAMPLE_MS 1000U

static void transition_to(state_machine_t *sm, auth_state_t next, uint64_t now_ms)
{
	if (sm->state == next)
		return;

	LOG_INFO("state: %s -> %s",
		 auth_state_to_string(sm->state), auth_state_to_string(next));
	sm->state = next;
	sm->entered_at_ms = now_ms;

	if (next == STATE_DHCP_RENEWING) {
		sm->dhcp_renew_requested = false;
		sm->dhcp_action_complete = false;
		sm->next_status_ms = now_ms;
	}
	if (next == STATE_ONLINE) {
		sm->retry_count = 0;
		sm->health_failures = 0;
		sm->link_failures = 0;
		sm->last_error[0] = '\0';
	}
}

static void stop_backend(state_machine_t *sm)
{
	auth_backend_t *backend = sm->deps.backend;

	if (!sm->backend_active)
		return;
	if (backend->stop != NULL)
		backend->stop(backend);
	if (backend->destroy != NULL)
		backend->destroy(backend);
	sm->backend_active = false;
}

static const char *begin_authentication(state_machine_t *sm)
{
	auth_backend_t *backend = sm->deps.backend;
	config_t effective_config = *sm->deps.config;
	auth_backend_init_args_t args = {
		.config = &effective_config,
		.profile = sm->deps.profile,
		.password = sm->deps.password,
		.dry_run = sm->deps.dry_run,
	};

	if (backend == NULL || backend->init == NULL || backend->start == NULL)
		return "authentication backend is unavailable";

	(void)safe_strcpy(effective_config.device, sizeof(effective_config.device), sm->device);
	if (backend->init(backend, &args) != 0) {
		if (backend->destroy != NULL)
			backend->destroy(backend);
		return "backend initialization failed";
	}

	sm->backend_active = true;
	if (backend->start(backend) != 0)
		return "backend start failed";
	return NULL;
}

static void fail_attempt(state_machine_t *sm, auth_state_t retry_state,
			 const char *reason, uint64_t now_ms)
{
	const retry_policy_t *policy = &sm->deps.config->retry_policy;
	uint64_t delay = (unsigned int)policy->initial_delay_sec;
	uint64_t max_delay = (unsigned int)policy->max_delay_sec;
	unsigned int i;

	(void)snprintf(sm->last_error, sizeof(sm->last_error), "%s", reason);
	LOG_WARN("%s", reason);
	if (sm->state == STATE_DHCP_RENEWING)
		dhcp_client_cancel(&sm->dhcp);
	stop_backend(sm);

	if (!policy->forever) {
		transition_to(sm, STATE_FAILED, now_ms);
		return;
	}

	for (i = 0; i < sm->retry_count && delay < max_delay; i++)
		delay *= 2;
	if (delay > max_delay)
		delay = max_delay;
	if (sm->retry_count < UINT_MAX)
		sm->retry_count++;

	sm->retry_after_ms = now_ms + delay * 1000U;
	transition_to(sm, retry_state, now_ms);
	LOG_WARN("retry scheduled in %llu second(s)", (unsigned long long)delay);
}

const char *auth_state_to_string(auth_state_t state)
{
	switch (state) {
	case STATE_INIT:
		return "INIT";
	case STATE_LOAD_CONFIG:
		return "LOAD_CONFIG";
	case STATE_WAIT_LINK:
		return "WAIT_LINK";
	case STATE_PREPARE_INTERFACE:
		return "PREPARE_INTERFACE";
	case STATE_AUTHENTICATING:
		return "AUTHENTICATING";
	case STATE_AUTH_SUCCESS:
		return "AUTH_SUCCESS";
	case STATE_DHCP_RENEWING:
		return "DHCP_RENEWING";
	case STATE_ONLINE:
		return "ONLINE";
	case STATE_AUTH_FAILED:
		return "AUTH_FAILED";
	case STATE_RECOVERING:
		return "RECOVERING";
	case STATE_FAILED:
		return "FAILED";
	case STATE_STOPPED:
		return "STOPPED";
	default:
		return "UNKNOWN";
	}
}

const char *sm_event_to_string(sm_event_t event)
{
	switch (event) {
	case SM_EVENT_NONE:
		return "NONE";
	case SM_EVENT_START:
		return "START";
	case SM_EVENT_CONFIG_LOADED:
		return "CONFIG_LOADED";
	case SM_EVENT_LINK_UP:
		return "LINK_UP";
	case SM_EVENT_LINK_DOWN:
		return "LINK_DOWN";
	case SM_EVENT_INTERFACE_READY:
		return "INTERFACE_READY";
	case SM_EVENT_AUTH_SUCCESS:
		return "AUTH_SUCCESS";
	case SM_EVENT_AUTH_FAILURE:
		return "AUTH_FAILURE";
	case SM_EVENT_AUTH_TIMEOUT:
		return "AUTH_TIMEOUT";
	case SM_EVENT_DHCP_SUCCESS:
		return "DHCP_SUCCESS";
	case SM_EVENT_DHCP_FAILURE:
		return "DHCP_FAILURE";
	case SM_EVENT_HEALTH_OK:
		return "HEALTH_OK";
	case SM_EVENT_HEALTH_FAILED:
		return "HEALTH_FAILED";
	case SM_EVENT_RETRY_TIMER:
		return "RETRY_TIMER";
	case SM_EVENT_STOP:
		return "STOP";
	default:
		return "UNKNOWN";
	}
}

void state_machine_init(state_machine_t *sm, const state_machine_deps_t *deps)
{
	memset(sm, 0, sizeof(*sm));
	sm->state = STATE_INIT;
	sm->entered_at_ms = now_msec();
	sm->deps = *deps;
	(void)safe_strcpy(sm->device, sizeof(sm->device), deps->config->device);
	if (deps->dry_run && sm->device[0] == '\0')
		(void)safe_strcpy(sm->device, sizeof(sm->device), deps->config->interface);
}

void state_machine_cleanup(state_machine_t *sm)
{
	dhcp_client_cancel(&sm->dhcp);
	stop_backend(sm);
}

void state_machine_stop(state_machine_t *sm)
{
	(void)state_machine_dispatch(sm, SM_EVENT_STOP);
}

static int dispatch_at(state_machine_t *sm, sm_event_t event, uint64_t now_ms)
{
	const char *error;

	LOG_DEBUG("event %s in state %s",
		  sm_event_to_string(event), auth_state_to_string(sm->state));

	if (event == SM_EVENT_STOP) {
		state_machine_cleanup(sm);
		transition_to(sm, STATE_STOPPED, now_ms);
		return 0;
	}

	switch (sm->state) {
	case STATE_INIT:
		if (event == SM_EVENT_START)
			transition_to(sm, STATE_LOAD_CONFIG, now_ms);
		break;
	case STATE_LOAD_CONFIG:
		if (event == SM_EVENT_CONFIG_LOADED)
			transition_to(sm, STATE_WAIT_LINK, now_ms);
		break;
	case STATE_WAIT_LINK:
		if (event == SM_EVENT_LINK_UP)
			transition_to(sm, STATE_PREPARE_INTERFACE, now_ms);
		break;
	case STATE_PREPARE_INTERFACE:
		if (event == SM_EVENT_INTERFACE_READY) {
			error = begin_authentication(sm);
			if (error == NULL)
				transition_to(sm, STATE_AUTHENTICATING, now_ms);
			else
				fail_attempt(sm, STATE_AUTH_FAILED, error, now_ms);
		} else if (event == SM_EVENT_LINK_DOWN) {
			transition_to(sm, STATE_WAIT_LINK, now_ms);
		}
		break;
	case STATE_AUTHENTICATING:
		if (event == SM_EVENT_AUTH_SUCCESS) {
			sm->last_success_time = (uint64_t)time(NULL);
			transition_to(sm, STATE_AUTH_SUCCESS, now_ms);
		} else if (event == SM_EVENT_AUTH_FAILURE ||
			   event == SM_EVENT_AUTH_TIMEOUT || event == SM_EVENT_LINK_DOWN) {
			fail_attempt(sm, STATE_AUTH_FAILED, sm_event_to_string(event), now_ms);
		}
		break;
	case STATE_AUTH_SUCCESS:
	case STATE_DHCP_RENEWING:
	case STATE_ONLINE:
		if (event == SM_EVENT_AUTH_SUCCESS) {
			sm->last_success_time = (uint64_t)time(NULL);
		} else if (event == SM_EVENT_DHCP_SUCCESS) {
			transition_to(sm, STATE_ONLINE, now_ms);
		} else if (event == SM_EVENT_DHCP_FAILURE) {
			fail_attempt(sm, STATE_RECOVERING, "DHCP setup failed", now_ms);
		} else if (event == SM_EVENT_AUTH_FAILURE ||
			   event == SM_EVENT_AUTH_TIMEOUT || event == SM_EVENT_LINK_DOWN ||
			   event == SM_EVENT_HEALTH_FAILED) {
			fail_attempt(sm, STATE_RECOVERING, sm_event_to_string(event), now_ms);
		}
		break;
	case STATE_AUTH_FAILED:
	case STATE_RECOVERING:
		if (event == SM_EVENT_RETRY_TIMER)
			transition_to(sm, STATE_WAIT_LINK, now_ms);
		break;
	case STATE_FAILED:
	case STATE_STOPPED:
		break;
	default:
		return -1;
	}

	return 0;
}

int state_machine_dispatch(state_machine_t *sm, sm_event_t event)
{
	return dispatch_at(sm, event, now_msec());
}

static sm_event_t authentication_event(state_machine_t *sm, uint64_t now_ms)
{
	auth_backend_t *backend = sm->deps.backend;

	if (backend == NULL || backend->tick == NULL)
		return SM_EVENT_NONE;

	switch (backend->tick(backend, now_ms)) {
	case AUTH_BACKEND_EVENT_SUCCESS:
		return SM_EVENT_AUTH_SUCCESS;
	case AUTH_BACKEND_EVENT_FAILURE:
		return SM_EVENT_AUTH_FAILURE;
	case AUTH_BACKEND_EVENT_TIMEOUT:
		return SM_EVENT_AUTH_TIMEOUT;
	default:
		return SM_EVENT_NONE;
	}
}

static void resolve_device(state_machine_t *sm)
{
	const char *device = sm->dhcp.status_valid ? sm->dhcp.status.device : NULL;
	char resolved[sizeof(sm->device)];

	if (sm->deps.config->device[0] != '\0')
		return;

	if (netif_resolve_device(sm->deps.config->interface, device,
				 resolved, sizeof(resolved)) != 0) {
		if (sm->dhcp.status_valid) {
			sm->device[0] = '\0';
			sm->link_up = false;
		}
		if (!sm->device_reported_missing)
			LOG_WARN("waiting for netifd to resolve device for %s", sm->deps.config->interface);
		sm->device_reported_missing = true;
		return;
	}

	sm->device_reported_missing = false;
	if (strcmp(sm->device, resolved) != 0) {
		(void)safe_strcpy(sm->device, sizeof(sm->device), resolved);
		sm->next_link_sample_ms = 0;
		LOG_INFO("resolved %s to device %s", sm->deps.config->interface, sm->device);
	}
}

static dhcp_event_t sample_status(state_machine_t *sm, uint64_t now_ms)
{
	const config_t *cfg = sm->deps.config;
	dhcp_event_t event;
	uint64_t interval_ms = STATUS_SAMPLE_MS;

	if (sm->deps.dry_run)
		return DHCP_NO_EVENT;

	event = dhcp_client_poll(&sm->dhcp, now_ms);
	if (event != DHCP_NO_EVENT || sm->state == STATE_DHCP_RENEWING ||
	    now_ms < sm->next_status_ms ||
	    dhcp_client_is_busy(&sm->dhcp))
		return event;

	if (sm->state == STATE_WAIT_LINK && sm->device[0] == '\0')
		interval_ms = DHCP_SAMPLE_MS;
	if (sm->state == STATE_ONLINE && cfg->healthcheck_enable && cfg->dhcp_after_success)
		interval_ms = (uint64_t)cfg->online_check_interval_sec * 1000U;

	sm->next_status_ms = now_ms + interval_ms;
	if (dhcp_client_query(&sm->dhcp, cfg->interface, now_ms) != 0) {
		sm->dhcp.status_valid = false;
		return DHCP_STATUS_ERROR;
	}
	return event;
}

static int tick_dhcp(state_machine_t *sm, dhcp_event_t event, uint64_t now_ms)
{
	const config_t *cfg = sm->deps.config;

	if (sm->deps.dry_run)
		return dispatch_at(sm, SM_EVENT_DHCP_SUCCESS, now_ms);

	if (event == DHCP_ACTION_ERROR) {
		fail_attempt(sm, STATE_RECOVERING, "netifd DHCP request failed", now_ms);
		return 0;
	}
	if (event == DHCP_ACTION_READY) {
		sm->dhcp_action_complete = true;
		sm->next_status_ms = now_ms;
	}
	if (event == DHCP_STATUS_READY && sm->dhcp_action_complete &&
	    dhcp_is_online(&sm->dhcp.status)) {
		LOG_INFO("DHCP online: ip=%s gateway=%s dns=%s",
			 sm->dhcp.status.ip, sm->dhcp.status.gateway, sm->dhcp.status.dns);
		return dispatch_at(sm, SM_EVENT_DHCP_SUCCESS, now_ms);
	}
	if (now_ms - sm->entered_at_ms >= (uint64_t)cfg->dhcp_timeout_sec * 1000U) {
		const char *error = sm->dhcp.status_valid ? "DHCP timed out waiting for IPv4 and default route"
							 : "DHCP timed out waiting for netifd status";
		fail_attempt(sm, STATE_RECOVERING, error, now_ms);
		return 0;
	}

	if (event == DHCP_STATUS_READY && !sm->dhcp_renew_requested) {
		if (dhcp_client_request(&sm->dhcp, cfg->interface, now_ms) != 0) {
			fail_attempt(sm, STATE_RECOVERING, "failed to start netifd DHCP request", now_ms);
			return 0;
		}
		sm->dhcp_renew_requested = true;
	}

	if (now_ms >= sm->next_status_ms && !dhcp_client_is_busy(&sm->dhcp)) {
		sm->next_status_ms = now_ms + DHCP_SAMPLE_MS;
		if (dhcp_client_query(&sm->dhcp, cfg->interface, now_ms) != 0)
			sm->dhcp.status_valid = false;
	}

	return 0;
}

int state_machine_tick(state_machine_t *sm, uint64_t now_ms)
{
	const config_t *cfg = sm->deps.config;
	bool link_down = false;
	dhcp_event_t dhcp_event;
	sm_event_t auth_event;

	if (sm->state == STATE_INIT || sm->state == STATE_STOPPED)
		return 0;

	dhcp_event = sample_status(sm, now_ms);
	if (sm->state == STATE_WAIT_LINK && !sm->deps.dry_run)
		resolve_device(sm);
	if (now_ms >= sm->next_link_sample_ms) {
		sm->next_link_sample_ms = now_ms + LINK_SAMPLE_MS;
		sm->link_up = sm->deps.dry_run || netif_is_link_up(sm->device);
		link_down = watchdog_update(&sm->link_failures, sm->link_up);
	}

	switch (sm->state) {
	case STATE_LOAD_CONFIG:
		return dispatch_at(sm, SM_EVENT_CONFIG_LOADED, now_ms);
	case STATE_WAIT_LINK:
		if (sm->link_up)
			return dispatch_at(sm, SM_EVENT_LINK_UP, now_ms);
		break;
	case STATE_PREPARE_INTERFACE:
		return dispatch_at(sm, sm->link_up ? SM_EVENT_INTERFACE_READY :
						     SM_EVENT_LINK_DOWN, now_ms);
	case STATE_AUTHENTICATING:
		if (!sm->link_up)
			return dispatch_at(sm, SM_EVENT_LINK_DOWN, now_ms);
		auth_event = authentication_event(sm, now_ms);
		if (auth_event == SM_EVENT_NONE &&
		    now_ms - sm->entered_at_ms >= (uint64_t)cfg->auth_timeout_sec * 1000U)
			auth_event = SM_EVENT_AUTH_TIMEOUT;
		if (auth_event != SM_EVENT_NONE)
			return dispatch_at(sm, auth_event, now_ms);
		break;
	case STATE_AUTH_SUCCESS:
	case STATE_DHCP_RENEWING:
	case STATE_ONLINE:
		if ((sm->state != STATE_ONLINE && !sm->link_up) || link_down)
			return dispatch_at(sm, SM_EVENT_LINK_DOWN, now_ms);

		if (cfg->reauth_enable) {
			auth_event = authentication_event(sm, now_ms);
			if (auth_event == SM_EVENT_AUTH_FAILURE || auth_event == SM_EVENT_AUTH_TIMEOUT)
				return dispatch_at(sm, auth_event, now_ms);
			if (auth_event == SM_EVENT_AUTH_SUCCESS)
				(void)dispatch_at(sm, auth_event, now_ms);
		}

		if (sm->state == STATE_AUTH_SUCCESS) {
			if (!cfg->dhcp_after_success)
				return dispatch_at(sm, SM_EVENT_DHCP_SUCCESS, now_ms);
			transition_to(sm, STATE_DHCP_RENEWING, now_ms);
		} else if (sm->state == STATE_DHCP_RENEWING) {
			return tick_dhcp(sm, dhcp_event, now_ms);
		} else if (cfg->healthcheck_enable && cfg->dhcp_after_success) {
			if (dhcp_event == DHCP_STATUS_ERROR)
				sm->health_failures = 0;
			else if (dhcp_event == DHCP_STATUS_READY &&
				 watchdog_update(&sm->health_failures, dhcp_is_online(&sm->dhcp.status)))
				return dispatch_at(sm, SM_EVENT_HEALTH_FAILED, now_ms);
		}
		break;
	case STATE_AUTH_FAILED:
	case STATE_RECOVERING:
		if (now_ms >= sm->retry_after_ms)
			return dispatch_at(sm, SM_EVENT_RETRY_TIMER, now_ms);
		break;
	case STATE_FAILED:
	default:
		break;
	}

	return 0;
}

bool state_machine_is_stopped(const state_machine_t *sm)
{
	return sm == NULL || sm->state == STATE_STOPPED;
}
