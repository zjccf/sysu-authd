#include "netif.h"

#include "utils.h"

#include <net/if.h>
#include <stdio.h>
#include <unistd.h>

int netif_resolve_device(const char *interface, const char *netifd_device,
			 char *device, size_t device_len)
{
	if (netifd_device != NULL && *netifd_device != '\0')
		return safe_strcpy(device, device_len, netifd_device);
	if (access("/etc/openwrt_release", F_OK) != 0 &&
	    interface != NULL && if_nametoindex(interface) != 0)
		return safe_strcpy(device, device_len, interface);
	return -1;
}

bool netif_is_link_up(const char *device)
{
	char path[256];
	FILE *fp;
	char value[16];

	if (device == NULL || *device == '\0')
		return false;

	if (snprintf(path, sizeof(path), "/sys/class/net/%s/carrier", device) >=
	    (int)sizeof(path))
		return false;

	fp = fopen(path, "r");
	if (fp == NULL)
		return false;

	if (fgets(value, sizeof(value), fp) == NULL) {
		fclose(fp);
		return false;
	}
	fclose(fp);

	return value[0] == '1';
}

int netif_get_mac(const char *device, uint8_t mac[NETIF_MAC_LEN])
{
	char path[256];
	FILE *fp;
	unsigned int bytes[NETIF_MAC_LEN];
	int matched;
	size_t i;

	if (device == NULL || mac == NULL || *device == '\0')
		return -1;

	if (snprintf(path, sizeof(path), "/sys/class/net/%s/address", device) >=
	    (int)sizeof(path))
		return -1;

	fp = fopen(path, "r");
	if (fp == NULL)
		return -1;

	matched = fscanf(fp, "%02x:%02x:%02x:%02x:%02x:%02x",
			 &bytes[0], &bytes[1], &bytes[2],
			 &bytes[3], &bytes[4], &bytes[5]);
	fclose(fp);

	if (matched != (int)NETIF_MAC_LEN)
		return -1;

	for (i = 0; i < NETIF_MAC_LEN; i++)
		mac[i] = (uint8_t)bytes[i];

	return 0;
}
