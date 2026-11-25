#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "guard_logic.h"

// Home guard: Wi-Fi motion + sound activity log. Runs while enabled and Wi-Fi
// is connected (meant for the watch lying on its charger).
void guard_init(void);
void guard_set_enabled(bool on);       // remembered across restarts
bool guard_enabled(void);
bool guard_running(void);               // enabled and actually measuring
void guard_tick(void);                  // from the main loop: (re)start when Wi-Fi is there
// Sensors, each switched on/off on its own; the guard only uses the ones on.
void guard_set_sensors(bool motion, bool sound);
void guard_sensors(bool *motion, bool *sound);

// Calibration, independent per sensor (beep-guided):
//  motion: beep, 5 s, 20 s still / beep, 5 s, 20 s moving / beep, 5 s, 20 s still / 3 beeps
//  sound:  beep, 5 s, 20 s silent / 3 beeps
typedef enum { GUARD_CAL_NONE, GUARD_CAL_MOTION, GUARD_CAL_SOUND } guard_cal_t;
bool guard_calibrate_start(guard_cal_t kind);
void guard_calibrate_cancel(void);
guard_cal_t guard_calibrating(void);
int guard_calibrate_step(void);         // 0 none, 1.. (odd = the 5 s pause)
int guard_calibrate_left(void);         // seconds left in the step
const char *guard_calibrate_msg(void);  // result ("" none)
bool guard_motion_calibrated(void);
bool guard_sound_calibrated(void);
// thread-safe copies for the UI and MCP
void guard_live(float *motion, float *motion_thr, float *sound_db, float *sound_thr, bool *calibrated);
gl_summary_t guard_summary(int minutes);
int guard_events(gl_event_t *out, int max);
void guard_debug(float *jitter, uint32_t *frames);
