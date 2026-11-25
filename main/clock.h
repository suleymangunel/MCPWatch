#pragma once

#include <stdbool.h>
#include "driver/i2c_master.h"

// Local time zone (Turkey, UTC+3, no DST), POSIX format.
#define CLOCK_TZ "<+03>-3"

// Reads the PCF85063 (which keeps UTC) into the system clock and sets the
// local time zone. If the RTC lost power or holds an impossible date it is set
// from the firmware build time. Returns true if the RTC time was valid.
bool clock_init(i2c_master_bus_handle_t bus);

// Writes the current system time (e.g. just synced from NTP) into the RTC.
void clock_save_system_time(void);
