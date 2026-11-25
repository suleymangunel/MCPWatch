#pragma once
#include <stdbool.h>
#include "lvgl.h"

// "Wardenclyffe" background life on the fixed bottom layer, over the tower blueprint
// (face_bg565.c). The animation shows the real message state of the watch:
//   idle (dome glows softly), checking (sparks on the dome), message in (lightning
//   strikes the dome, the charge runs down the tower), awaiting a reply (the dome
//   pulses red), reply sent (the charge climbs up, rings fly out), no link (dark,
//   a weak spark now and then), live listening (rings stream out).
// `visible` says when it runs (face or desktop on screen, screen on).
void tower_anim_init(lv_obj_t *layer, bool (*visible)(void));
