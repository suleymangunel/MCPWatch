#pragma once
#include "lvgl.h"
void ui_mcp_build(void);
void ui_mcp_open(void);
void ui_mcp_tick(lv_obj_t *active_screen);
// The "Claude Desktop" page straight from the desktop (Buddy icon); back returns there.
void ui_mcp_open_buddy(void);
