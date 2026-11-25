#pragma once
#include <stdbool.h>
#include <stddef.h>

// Screenshot of what the display shows (bottom layer + active screen + top layer),
// saved as a 24-bit BMP to /sdcard/screenshots/DDMMYYYYHHMMSS.bmp, with a shutter
// sound, a white flash and a short note. Call from a task other than LVGL's (BOOT
// button task); takes the display lock itself. Blocks about a second.
bool screenshot_take(void);
