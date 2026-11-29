#pragma once
#include <stdbool.h>

// Low-battery warning: below the threshold (20 %; 10-90 % in steps of 10 to choose in Settings >
// Charge with Developer mode on) and again at every 10 % below it (80 -> 80, 70, ..., 10),
// not on USB, the watch vibrates,
// shows "put the watch on the charger" and sends the same as a macOS notification
// through the queue server. Each threshold warns once; USB or threshold + 5 % resets it. The
// state survives deep sleep (RTC memory), so a wake-up does not repeat the warning.
void battery_warn_tick(void);  // call from the main loop on every pass (not the LVGL task): checks every 5 s
int battery_warn_level(void);
#define BATTERY_WARN_DEFAULT 20
int battery_warn_threshold(void);  // the first warning threshold in use (%)  // lowest threshold warned since the last reset (100 = none)
