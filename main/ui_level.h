#pragma once

#include <stdbool.h>
#include "lvgl.h"

void ui_level_build(void);
void ui_level_open(void);
// true while the Level screen is shown: no sleep timer (nobody touches it)
bool ui_level_active(void);
