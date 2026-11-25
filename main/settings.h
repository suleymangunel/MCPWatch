#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "wrist_gesture.h"

// NVS namespace for all stored settings (MCP token, queue host, user settings, timers).
// Firmware before 2026-11-25 used "saat"; settings_load() moves those entries over once.
#define SETTINGS_NVS_NS "mcpwatch"

// Persistent user settings (NVS namespace SETTINGS_NVS_NS).
void settings_load(void);

wrist_gesture_t settings_get_gesture(void);
void settings_set_gesture(wrist_gesture_t g);

uint8_t settings_get_brightness(void);      // 10-100 %
void settings_set_brightness(uint8_t pct);

uint16_t settings_get_sleep_s(void);        // screen-off timeout, seconds
void settings_set_sleep_s(uint16_t s);

bool settings_get_wifi(void);
void settings_set_wifi(bool on);

bool settings_get_bt(void);
void settings_set_bt(bool on);

// small signed values (e.g. calibration offsets in 0.01 deg)
int32_t settings_get_i32(const char *key, int32_t def);
void settings_set_i32(const char *key, int32_t v);

// one-time flags
bool settings_get_flag(const char *key);
void settings_set_flag(const char *key, bool v);
