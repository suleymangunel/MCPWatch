#pragma once
#include "lvgl.h"
void ui_mcp_build(void);
void ui_mcp_open(void);
void ui_mcp_tick(lv_obj_t *active_screen);
// The Buddy app (desktop icon): a menu with the Claude Code and Claude Desktop pages.
void ui_mcp_open_buddy(void);
