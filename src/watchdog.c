#include "watchdog.h"

#define FAILED_CHECK_LIMIT 3U

bool watchdog_update(unsigned int *failed_checks, bool healthy)
{
	if (healthy)
		*failed_checks = 0;
	else if (*failed_checks < FAILED_CHECK_LIMIT)
		(*failed_checks)++;
	return *failed_checks >= FAILED_CHECK_LIMIT;
}
