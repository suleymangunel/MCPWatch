#pragma once
#include <stdbool.h>

#include "lvgl.h"

// Same setup as bsp_display_start(), but keeps the panel handles so the
// AMOLED can be put into sleep mode before deep sleep.
lv_display_t *display_start(bool dark);  // dark: backlight off, panel off (timed wake-ups)
// Panel output on/off while the system keeps running (DISPON / DISPOFF).
void display_panel_on(bool on);
// Stops LVGL, brightness 0, DISPOFF + SLPIN, touch controller hibernate.
void display_sleep(void);
