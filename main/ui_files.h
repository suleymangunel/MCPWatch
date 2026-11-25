#pragma once

#include <stdbool.h>
#include "lvgl.h"

// "Files" app: web file server, SD card / watch memory browsers, search,
// new folder, delete, SD format.
void ui_files_build(void);
void ui_files_open(void);
void ui_files_tick(lv_obj_t *active_screen);
// true while the web server runs or a long job (format, search, delete) is busy:
// the watch must not go to sleep then
bool ui_files_keep_awake(void);
// true while an SD format runs (started on the watch or from the browser):
// the sleep timer is stopped completely, the screen stays on
bool ui_files_block_timer(void);
