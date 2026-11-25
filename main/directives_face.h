#pragma once
#include <stdbool.h>
#include "lvgl.h"
// The watch face: "prime directives" screen, all text (see directives_face.c).
void dir_build(lv_obj_t *face);
void dir_frame(lv_obj_t *parent);  // the quarter-circle corner marks (drawn on the bottom layer)
void dir_show(void);      // type it out (after every wake-up)
bool dir_typing(void);    // still typing: the sleep timer waits
