#define _GNU_SOURCE

#include "dhcp.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define NETIFD_CALL_TIMEOUT_MS 3000U
#define NETIFD_OUTPUT_SIZE 1024U
#define DEFAULT_ROUTE_FILTER "@.route[@.target=\"0.0.0.0\" && @.mask=0]"

/* Read all fields from one netifd reply. The generated assignments are parsed
 * as data by the daemon and never evaluated by a shell. */
static const char status_command[] =
	"snapshot=$(ubus -S -t 2 call \"$1\" status) || exit 2\n"
	"exec jsonfilter -s \"$snapshot\" -l 1 "
	"-e 'UP=@.up' -e 'PENDING=@.pending' -e 'DEVICE=@.device' "
	"-e 'IP=@[\"ipv4-address\"][0].address' "
	"-e 'ROUTE=" DEFAULT_ROUTE_FILTER ".target' "
	"-e 'GATEWAY=" DEFAULT_ROUTE_FILTER ".nexthop' "
	"-e 'DNS=@[\"dns-server\"][0]'";

static bool find_field(const char *output, const char *name, char *value, size_t size)
{
	size_t name_len = strlen(name);

	while (strncmp(output, "export ", 7) == 0) {
		const char *assignment = output + 7;
		const char *end = strstr(assignment, "; ");
		const char *eq = strchr(assignment, '=');

		if (end == NULL || eq == NULL || eq >= end)
			return false;

		if ((size_t)(eq - assignment) == name_len &&
		    strncmp(assignment, name, name_len) == 0) {
			const char *start = eq + 1;
			size_t length;

			if (end - start >= 2 && *start == '\'' && end[-1] == '\'') {
				start++;
				end--;
			}
			length = (size_t)(end - start);
			if (length == 0 || length >= size)
				return false;
			memcpy(value, start, length);
			value[length] = '\0';
			return true;
		}
		output = end + 2;
	}
	return false;
}

static bool parse_status(const char *output, dhcp_status_t *status)
{
	struct in_addr ipv4;
	char up[2], pending[2], route[64];

	memset(status, 0, sizeof(*status));
	if (!find_field(output, "UP", up, sizeof(up)) ||
	    !find_field(output, "PENDING", pending, sizeof(pending)) ||
	    strspn(up, "01") != 1 || strspn(pending, "01") != 1)
		return false;

	status->up = up[0] == '1';
	status->pending = pending[0] == '1';
	(void)find_field(output, "DEVICE", status->device, sizeof(status->device));
	status->has_ipv4 = find_field(output, "IP", status->ip, sizeof(status->ip)) &&
			   inet_pton(AF_INET, status->ip, &ipv4) == 1;
	if (!status->has_ipv4)
		status->ip[0] = '\0';
	status->has_default_route = find_field(output, "ROUTE", route, sizeof(route)) &&
				    strcmp(route, "0.0.0.0") == 0;
	if (find_field(output, "GATEWAY", status->gateway, sizeof(status->gateway)) &&
	    (inet_pton(AF_INET, status->gateway, &ipv4) != 1 || ipv4.s_addr == 0))
		status->gateway[0] = '\0';
	(void)find_field(output, "DNS", status->dns, sizeof(status->dns));
	return true;
}

static int start_call(dhcp_client_t *client, const char *interface,
		      const char *method, uint64_t now_ms)
{
	char object[sizeof("network.interface.") + SYSU_AUTHD_MAX_STR];
	int output[2];
	pid_t child;
	int len;

	if (dhcp_client_is_busy(client))
		return -1;
	len = snprintf(object, sizeof(object), "network.interface.%s", interface);
	if (len < 0 || (size_t)len >= sizeof(object))
		return -1;
	if (pipe2(output, O_CLOEXEC | O_NONBLOCK) != 0)
		return -1;

	child = fork();
	if (child == 0) {
		int devnull;

		(void)close(output[0]);
		if (setpgid(0, 0) != 0 || dup2(output[1], STDOUT_FILENO) < 0)
			_exit(127);
		if (output[1] == STDOUT_FILENO) {
			if (fcntl(STDOUT_FILENO, F_SETFD, 0) != 0)
				_exit(127);
		} else {
			(void)close(output[1]);
		}
		devnull = open("/dev/null", O_WRONLY | O_CLOEXEC);
		if (devnull >= 0) {
			(void)dup2(devnull, STDERR_FILENO);
			if (devnull != STDERR_FILENO)
				(void)close(devnull);
		}

		if (method != NULL)
			execlp("ubus", "ubus", "-S", "-t", "2", "call", object, method,
			       (char *)NULL);
		else
			execl("/bin/sh", "sh", "-c", status_command, "sysu-authd", object,
			      (char *)NULL);
		_exit(127);
	}

	(void)close(output[1]);
	if (child < 0) {
		(void)close(output[0]);
		return -1;
	}

	(void)setpgid(child, child);
	client->child = child;
	client->output_fd = output[0];
	client->action = method != NULL;
	client->timed_out = false;
	client->deadline_ms = now_ms + NETIFD_CALL_TIMEOUT_MS;
	return 0;
}

static bool read_reply(int fd, char *output, size_t size)
{
	size_t used = 0;

	while (used < size - 1) {
		ssize_t received = read(fd, output + used, size - 1 - used);

		if (received > 0) {
			used += (size_t)received;
		} else if (received == 0) {
			output[used] = '\0';
			return true;
		} else if (errno != EINTR) {
			return false;
		}
	}
	return false;
}

static void kill_call(pid_t child)
{
	if (kill(-child, SIGKILL) != 0)
		(void)kill(child, SIGKILL);
}

bool dhcp_client_is_busy(const dhcp_client_t *client)
{
	return client->child > 0;
}

int dhcp_client_query(dhcp_client_t *client, const char *interface, uint64_t now_ms)
{
	return start_call(client, interface, NULL, now_ms);
}

int dhcp_client_request(dhcp_client_t *client, const char *interface, uint64_t now_ms)
{
	const char *method;

	if (!client->status_valid)
		return -1;

	method = client->status.up || client->status.pending ? "renew" : "up";
	return start_call(client, interface, method, now_ms);
}

dhcp_event_t dhcp_client_poll(dhcp_client_t *client, uint64_t now_ms)
{
	int code = 0;
	pid_t reaped;
	bool exited;
	dhcp_event_t event;

	if (!dhcp_client_is_busy(client))
		return DHCP_NO_EVENT;

	reaped = waitpid(client->child, &code, WNOHANG);
	if (reaped == 0 || (reaped < 0 && errno == EINTR)) {
		if (now_ms >= client->deadline_ms && !client->timed_out) {
			kill_call(client->child);
			client->timed_out = true;
		}
		return DHCP_NO_EVENT;
	}

	exited = reaped == client->child && !client->timed_out && WIFEXITED(code);
	if (client->action) {
		event = exited && WEXITSTATUS(code) == 0 ? DHCP_ACTION_READY : DHCP_ACTION_ERROR;
	} else {
		char output[NETIFD_OUTPUT_SIZE];

		/* jsonfilter returns 1 when optional fields are absent. UP and
		 * PENDING must still be present to accept a snapshot. */
		client->status_valid = exited && WEXITSTATUS(code) <= 1 &&
				       read_reply(client->output_fd, output, sizeof(output)) &&
				       parse_status(output, &client->status);
		event = client->status_valid ? DHCP_STATUS_READY : DHCP_STATUS_ERROR;
	}

	(void)close(client->output_fd);
	client->child = 0;
	return event;
}

void dhcp_client_cancel(dhcp_client_t *client)
{
	if (!dhcp_client_is_busy(client))
		return;

	kill_call(client->child);
	while (waitpid(client->child, NULL, 0) < 0 && errno == EINTR)
		;
	(void)close(client->output_fd);
	client->child = 0;
}

bool dhcp_is_online(const dhcp_status_t *status)
{
	return status != NULL && status->up && status->has_ipv4 && status->has_default_route;
}
