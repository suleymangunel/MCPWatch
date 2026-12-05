#pragma once
// Battery log for the battery-life measurement (README, Power): the battery in NVS, once per wake-up and
// every 15 min while awake, the last BATTERY_LOG_N readings. Also while the watch sleeps between timed
// checks it keeps its own record; read it with the MCP resource watch://battery-log.
#include <stdbool.h>
#include <stdint.h>

#define BATTERY_LOG_N 96   // 24 h of 15-minute timed checks

typedef struct {
    uint32_t t;      // epoch s (UTC)
    uint16_t mv;     // battery voltage
    int8_t pct;      // percent_now (from the voltage), -1 unknown
    uint8_t flags;   // BATTERY_LOG_USB | _CHARGING | _TIMED
} battery_log_rec_t;

#define BATTERY_LOG_USB      0x01
#define BATTERY_LOG_CHARGING 0x02
#define BATTERY_LOG_TIMED    0x04  // written on a timed (silent) wake-up

// main loop, every turn: writes once ~2 s after the start of a wake-up and then every 15 min
void battery_log_tick(bool timed_wake);
// oldest first; returns the number of records copied
int battery_log_read(battery_log_rec_t *out, int max);
