#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

// "Time" app: alarms, stopwatch, countdown timer, reminders + ring screen.
void ui_time_build(void);
void ui_time_open(void);
void ui_time_tick(lv_obj_t *active_screen);   // also starts ringing when an event is due
bool ui_time_ringing(void);
// seconds until the next alarm/timer/reminder (0 = due now), -1 = nothing pending
int64_t ui_time_next_event_in(void);
// "07:30" of the next alarm for the watch face, or "" if none
void ui_time_next_alarm_text(char *out, int len);
