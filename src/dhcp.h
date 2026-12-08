#ifndef SYSU_AUTHD_DHCP_H
#define SYSU_AUTHD_DHCP_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#include "config.h"

typedef struct {
	bool up;
	bool pending;
	bool has_ipv4;
	bool has_default_route;
	char device[SYSU_AUTHD_MAX_STR];
	char ip[64];
	char gateway[64];
	char dns[128];
} dhcp_status_t;

typedef enum {
	DHCP_NO_EVENT,
	DHCP_STATUS_READY,
	DHCP_STATUS_ERROR,
	DHCP_ACTION_READY,
	DHCP_ACTION_ERROR
} dhcp_event_t;

typedef struct {
	dhcp_status_t status;
	bool status_valid;
	pid_t child;
	int output_fd;
	bool action;
	bool timed_out;
	uint64_t deadline_ms;
} dhcp_client_t;

bool dhcp_client_is_busy(const dhcp_client_t *client);
int dhcp_client_query(dhcp_client_t *client, const char *interface, uint64_t now_ms);
int dhcp_client_request(dhcp_client_t *client, const char *interface, uint64_t now_ms);
dhcp_event_t dhcp_client_poll(dhcp_client_t *client, uint64_t now_ms);
void dhcp_client_cancel(dhcp_client_t *client);
bool dhcp_is_online(const dhcp_status_t *status);

#endif
