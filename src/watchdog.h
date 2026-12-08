#ifndef SYSU_AUTHD_WATCHDOG_H
#define SYSU_AUTHD_WATCHDOG_H

#include <stdbool.h>

bool watchdog_update(unsigned int *failed_checks, bool healthy);

#endif
