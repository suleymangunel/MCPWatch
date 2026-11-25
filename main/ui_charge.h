#pragma once
#include "lvgl.h"
// "Charge" app: battery state and the charging mode (Normal / Limit ~80 % / Off).
void ui_charge_build(void);
void ui_charge_open(void);
void ui_charge_tick(lv_obj_t *active_screen);
void ui_charge_apply_saved(void);   // at start-up: write the saved mode to the PMIC
