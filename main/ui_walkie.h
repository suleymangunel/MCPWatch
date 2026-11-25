#pragma once

#include <stdbool.h>
#include "lvgl.h"

void ui_walkie_build(void);
void ui_walkie_open(void);
void ui_walkie_tick(lv_obj_t *active_screen);
// MCP live listening: switch the walkie on/off from another task, silently (no
// question, no sound, screen untouched); minutes > 0 = stops by itself after that
void ui_walkie_remote(bool on, int minutes);
// true while the walkie is on (its screen or in the background): the watch
// must not sleep (only the screen may go dark)
bool ui_walkie_active(void);
// for the watch face: OFF / STARTING / ON / LIVE n (n = browsers listening)
const char *ui_walkie_state(char *buf, int len);
