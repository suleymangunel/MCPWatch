#pragma once

#include <stdbool.h>

typedef void (*ui_sleep_cb_t)(void);

// Build all screens. Call with the display lock held.
void ui_init(const char *wake_info, ui_sleep_cb_t on_sleep_now);
// Refresh the visible screen (call about every 200 ms, display lock held).
void ui_tick(float face_up);
// Screen off while the system stays awake (web server, long jobs). The next
// touch only turns the screen back on; it does not reach the widgets below.
void ui_screen_off(void);
void ui_screen_on(void);
bool ui_screen_is_off(void);
// Message box on top of everything (thread-safe: takes the display lock).
void ui_notify(const char *text, bool vibrate);
