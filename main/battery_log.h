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
// bits 3-4: what woke the watch (wrist_wake_reason_t: 0 power-on / reset, 1 gesture, 2 button, 3 timer)
#define BATTERY_LOG_WAKE(f)   (((f) >> 3) & 3)
// bits 5-7: why the chip last reset (0 deep sleep, 1 power-on, 2 software, 3 panic, 4 watchdog, 5 brownout,
// 6 USB, 7 other) - a "power-on" wake that was really a crash or a brown-out shows here
#define BATTERY_LOG_RESET(f)  (((f) >> 5) & 7)

// main loop, every turn: writes once ~2 s after the start of a wake-up and then every 15 min;
// wake_reason is the wrist_wake_reason_t of this wake-up
void battery_log_tick(int wake_reason);
// oldest first; returns the number of records copied
int battery_log_read(battery_log_rec_t *out, int max);
