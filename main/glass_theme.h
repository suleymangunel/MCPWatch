#pragma once
// "Smoked glass + glass blue" theme shared by the watch face and the desktop.
#include "lvgl.h"

#define GL_BG      0x0e1822   // dark blue-black glass (edges darkened by the vignette)
#define GL_BG_LOW  0x0b131b
#define GL_TEXT    0x9fdcff   // glass blue
#define GL_MARK    0x3a7aa8   // lines, rings
#define GL_DIM     0x123048   // things under the glass
#define GL_SHADOW  0x3d6f8f   // text shadow: a few tones darker than GL_TEXT

const lv_font_t *glass_font(int size);       // JetBrains Mono Bold (22/26 also LV_SYMBOL fallback), cached
void glass_background(lv_obj_t *scr);         // glass colour + dome vignette (call before adding content)
lv_obj_t *glass_shadow_label(lv_obj_t *label); // a shadow copy under a label (keeps text in sync: call again)
void glass_icon(lv_obj_t *icon_box);          // restyle an app_icon() for the theme
// LVGL theme layer on top of the default one: lists, keyboard, text areas, dropdowns, rollers
void glass_theme_install(lv_display_t *disp);
