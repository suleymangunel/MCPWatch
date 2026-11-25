// Shared UI building blocks (implemented in ui.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#define C_BG      0x0e1822   // smoked glass (glass_theme.h)
#define C_CARD    0x0f1a24   // darker glass panel
#define C_ACCENT  0x3a7aa8   // glass-blue accent (rings, primary buttons, switches)
#define C_DIM     0x6f9ab8   // dim glass blue
#define C_GOOD    0x30d158
#define C_WARN    0xff9f0a
#define C_BAD     0xff453a

lv_obj_t *new_screen(void);
void go(lv_obj_t *scr, bool forward);
lv_obj_t *pill_button(lv_obj_t *parent, const char *text, int w, int h);
// title bar with a back button; returns a vertically scrolling column
lv_obj_t *page(lv_obj_t *scr, const char *title, lv_event_cb_t back_cb);
lv_obj_t *card(lv_obj_t *parent);
lv_obj_t *row(lv_obj_t *parent, const char *label);
// short note at the bottom, gone after 2.5 s (LVGL context / display lock held)
void ui_toast(const char *text);
lv_obj_t *small_label(lv_obj_t *parent);
lv_obj_t *app_icon(lv_obj_t *parent, const char *glyph, uint32_t color, const char *caption, lv_event_cb_t cb);
void swipe_back(lv_obj_t *scr, lv_obj_t *back);
void ui_go_desktop(void);
void ui_go_face(void);
void ui_go_wifi_page(void);
void ui_go_settings(void);            // back to Settings (from its sub-pages)
lv_obj_t *ui_settings_screen(void);
