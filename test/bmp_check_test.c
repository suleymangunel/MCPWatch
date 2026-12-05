// Host test of the Files preview's BMP header check (main/bmp_check.h): a file from the SD card must never
// make the decoder read outside it.
//   cc -Wall -Wextra -Werror -I../main bmp_check_test.c -o /tmp/bct && /tmp/bct
#include <stdio.h>
#include <string.h>

#include "bmp_check.h"

static int fails, checks;

static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

// a header for a w x h picture at bpp, with `data` bytes of pixels after it; returns the file size
static long make(uint8_t *f, int32_t w, int32_t h, int bpp, uint32_t comp, long data)
{
    memset(f, 0, 64);
    f[0] = 'B';
    f[1] = 'M';
    put32(f + 10, 54);
    put32(f + 18, (uint32_t)w);
    put32(f + 22, (uint32_t)h);
    f[28] = bpp;
    put32(f + 30, comp);
    return 54 + data;
}

static void expect(const char *name, const uint8_t *f, long n, bool want)
{
    bmp_geo_t g;
    bool got = bmp_geometry(f, n, &g);
    checks++;
    if (got != want) {
        printf("FAIL %s: %s, want %s\n", name, got ? "accepted" : "refused", want ? "accepted" : "refused");
        fails++;
    }
    if (got && (int64_t)g.off + (int64_t)g.row * g.h > n) {  // the decoder's promise: every row inside the file
        printf("FAIL %s: rows reach past the end\n", name);
        fails++;
    }
}

int main(void)
{
    static uint8_t f[64];
    // ordinary pictures (size check on the header only: the pixel bytes are not read here)
    expect("2x2, 24 bit", f, make(f, 2, 2, 24, 0, 16), true);
    expect("2x2, 24 bit, one byte short", f, make(f, 2, 2, 24, 0, 15), false);
    expect("410x502, 24 bit", f, make(f, 410, 502, 24, 0, 1232 * 502), true);
    expect("top-down 4x3, 32 bit", f, make(f, 4, -3, 32, 3, 48), true);
    expect("16 bit bit-fields", f, make(f, 3, 3, 16, 3, 24), true);
    // refused kinds
    expect("8 bit (palette)", f, make(f, 2, 2, 8, 0, 8), false);
    expect("RLE compression", f, make(f, 2, 2, 24, 1, 16), false);
    expect("zero width", f, make(f, 0, 2, 24, 0, 16), false);
    expect("negative width", f, make(f, -2, 2, 24, 0, 16), false);
    expect("height INT32_MIN", f, make(f, 2, (int32_t)0x80000000, 24, 0, 16), false);
    expect("not BM", (const uint8_t *)"XM", 60, false);
    expect("header cut", f, 54, false);
    // the overflow found in review 25 (C3): a huge width made w*bpp wrap to a tiny row size, and a
    // 62-byte file passed the size check
    expect("w=134217729 bpp 32, 62 bytes", f, make(f, 134217729, 2, 32, 0, 8), false);
    expect("w=178956971 bpp 24, 62 bytes", f, make(f, 178956971, 2, 24, 0, 8), false);
    expect("w=268435457 bpp 16, 62 bytes", f, make(f, 268435457, 2, 16, 0, 8), false);
    expect("w just over the limit", f, make(f, BMP_MAX_SIDE + 1, 1, 24, 0, 1L << 20), false);
    expect("h just over the limit", f, make(f, 1, BMP_MAX_SIDE + 1, 24, 0, 1L << 20), false);
    expect("w at the limit, rows present", f, make(f, BMP_MAX_SIDE, 1, 32, 0, BMP_MAX_SIDE * 4), true);
    expect("pixel offset past the end", f, (put32(f + 10, 0xFFFFFF00), 54 + 16), false);
    printf("bmp header: %d checks, %d failed - %s\n", checks, fails, fails ? "FAILED" : "ALL PASSED");
    return fails != 0;
}
