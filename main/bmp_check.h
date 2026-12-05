#pragma once
// The BMP header check of the Files preview (ui_files.c), kept apart so the host test
// (test/bmp_check_test.c) can run it: the file comes from the SD card (web upload, a Claude
// Desktop folder push, another computer), so every number in it is checked before use.
#include <stdbool.h>
#include <stdint.h>

#define BMP_MAX_SIDE 16384  // wider or taller is refused (and keeps every size below in range)

typedef struct {
    uint32_t off;   // start of the pixel rows
    int32_t w, h;   // h positive; top_down tells the row order
    int bpp;        // 16, 24 or 32
    int row;        // bytes per row, padded to 4
    bool top_down;
} bmp_geo_t;

static inline uint32_t bmp_rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static inline uint16_t bmp_rd16(const uint8_t *p) { return p[0] | p[1] << 8; }

// true when d[0..n) is a BMP we can show and every pixel row lies inside the file
static inline bool bmp_geometry(const uint8_t *d, long n, bmp_geo_t *g)
{
    if (!d || n <= 54 || d[0] != 'B' || d[1] != 'M') return false;
    g->off = bmp_rd32(d + 10);
    int64_t w = (int32_t)bmp_rd32(d + 18), h = (int32_t)bmp_rd32(d + 22);
    g->bpp = bmp_rd16(d + 28);
    int comp = (int)bmp_rd32(d + 30);
    g->top_down = h < 0;
    if (h < 0) h = -h;  // int64: also fine for INT32_MIN
    // 0 = plain; 3 = bit fields (16-bit RGB565 / 32-bit BGRA as written by most tools)
    if (w <= 0 || h <= 0 || w > BMP_MAX_SIDE || h > BMP_MAX_SIDE) return false;
    if ((g->bpp != 16 && g->bpp != 24 && g->bpp != 32) || (comp != 0 && comp != 3)) return false;
    int64_t row = (w * g->bpp + 31) / 32 * 4;
    if ((int64_t)g->off + row * h > (int64_t)n) return false;
    g->w = (int32_t)w;
    g->h = (int32_t)h;
    g->row = (int)row;
    return true;
}
