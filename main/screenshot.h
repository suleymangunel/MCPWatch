#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// What the display shows (bottom layer + active screen + top layer) as one
// 410x502 RGB888 picture in PSRAM (16-byte aligned). No sound, no flash, nothing
// saved. Release with free(). Takes the display lock itself: call from a task
// other than LVGL's. NULL when out of memory.
uint8_t *screenshot_capture(void);

// BOOT button: capture, then a white flash, a shutter sound, a 24-bit BMP at
// /sdcard/screenshots/DDMMYYYYHHMMSS.bmp and a short note. Blocks about a second.
bool screenshot_take(void);

// MCP screenshot tool: capture and encode as JPEG in memory. Silent: no sound,
// no flash, nothing saved. *out is released with free().
bool screenshot_jpeg(uint8_t **out, size_t *len);
