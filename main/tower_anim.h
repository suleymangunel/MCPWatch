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

// Settings > Animations (NVS "anim"):
//   FULL    - 20 frames/s, everything above plus the idle life (stars, beacon, scan band)
//   REDUCED - 10 frames/s, only the states (lightning, red pulse, sparks, rings); idle = a still glow
//   OFF     - 2 updates/s, nothing moves: the dome only shows the state by its colour
typedef enum { TOWER_ANIM_FULL = 0, TOWER_ANIM_REDUCED, TOWER_ANIM_OFF } tower_anim_mode_t;
void tower_anim_set_mode(tower_anim_mode_t m);
