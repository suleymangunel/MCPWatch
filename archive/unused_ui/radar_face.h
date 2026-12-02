#pragma once

#include "lvgl.h"

// Air-traffic-control style radar watch face: green phosphor on black, a sweep
// (one turn ~46 s) with a fading trail, and the hour /
// minute shown as two radar targets that light up when the sweep passes.
void radar_build(lv_obj_t *screen);
// once per second: bottom texts
void radar_set_text(const char *time_hms, const char *info_line);
