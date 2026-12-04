#pragma once

#include <stdbool.h>
#include "driver/i2c_master.h"

// Time zones for Settings > Time zone: a label for the list and the POSIX TZ string (with the
// daylight-saving rules). Stored in NVS ("tz") as the index: only ever ADD new zones at the end.
typedef struct {
    const char *label, *posix;
} clock_zone_t;
extern const clock_zone_t CLOCK_ZONES[];
extern const int CLOCK_ZONES_N;
#define CLOCK_ZONES_MAX_OPTS 768  // all labels joined by newlines, for the Settings list
#define CLOCK_ZONE_DEFAULT 0  // UTC+3 Istanbul (the zone before the setting existed)

int clock_zone(void);           // the index in use
void clock_set_zone(int index); // stores it and switches the local time at once

// Reads the PCF85063 (which keeps UTC) into the system clock and sets the
// local time zone. If the RTC lost power or holds an impossible date it is set
// from the firmware build time. Returns true if the RTC time was valid.
bool clock_init(i2c_master_bus_handle_t bus);

// Writes the current system time (e.g. just synced from NTP) into the RTC.
void clock_save_system_time(void);
