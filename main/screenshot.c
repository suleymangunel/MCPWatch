// Screenshot: LVGL renders the three layers the user sees into memory (the panel
// cannot be read back) and they are blended into one 24-bit picture
// (screenshot_capture). Two users of that one capture:
//  - BOOT held: flash + shutter sound, written as BMP to the SD card (header + pixel rows)
//  - MCP screenshot tool: encoded as JPEG in memory, silent, nothing saved
#include "screenshot.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "alert.h"
#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "esp_jpeg_enc.h"
#include "esp_log.h"
#include "glass_theme.h"
#include "lvgl.h"
#include "storage.h"
#include "ui_common.h"

static const char *TAG = "shot";

#define W 410
#define H 502
#define ROW ((W * 3 + 3) & ~3)  // BMP rows are padded to 4 bytes

// blend one ARGB8888 snapshot of a layer onto the RGB picture
static void blend(uint8_t *rgb, lv_obj_t *layer)
{
    lv_draw_buf_t *b = lv_snapshot_take(layer, LV_COLOR_FORMAT_ARGB8888);
    if (!b) {
        ESP_LOGW(TAG, "snapshot failed");
        return;
    }
    // the snapshot covers the object plus its extra draw area
    lv_area_t c;
    lv_obj_get_coords(layer, &c);
    int bw = b->header.w, bh = b->header.h, stride = b->header.stride;
    int ox = c.x1 - (bw - lv_area_get_width(&c)) / 2, oy = c.y1 - (bh - lv_area_get_height(&c)) / 2;
    for (int y = 0; y < bh; y++) {
        int sy = oy + y;
        if (sy < 0 || sy >= H) continue;
        const uint8_t *s = b->data + y * stride;
        for (int x = 0; x < bw; x++, s += 4) {
            int sx = ox + x;
            if (sx < 0 || sx >= W) continue;
            uint32_t a = s[3];
            if (!a) continue;
            uint8_t *d = rgb + (sy * W + sx) * 3;  // R, G, B
            if (a == 255) {
                d[0] = s[2]; d[1] = s[1]; d[2] = s[0];
            } else {
                d[0] = (uint8_t)((s[2] * a + d[0] * (255 - a)) / 255);
                d[1] = (uint8_t)((s[1] * a + d[1] * (255 - a)) / 255);
                d[2] = (uint8_t)((s[0] * a + d[2] * (255 - a)) / 255);
            }
        }
    }
    lv_draw_buf_destroy(b);
}

static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static void put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }

static bool write_bmp(const char *path, const uint8_t *rgb)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    uint8_t h[54] = {'B', 'M'};
    uint32_t img = ROW * H;
    put32(h + 2, 54 + img);   // file size
    put32(h + 10, 54);        // pixel data offset
    put32(h + 14, 40);        // BITMAPINFOHEADER
    put32(h + 18, W);
    put32(h + 22, H);         // positive: rows bottom-up
    put16(h + 26, 1);         // planes
    put16(h + 28, 24);        // bits per pixel
    put32(h + 34, img);
    put32(h + 38, 2835);      // 72 dpi
    put32(h + 42, 2835);
    bool ok = fwrite(h, 1, 54, f) == 54;
    uint8_t *row = heap_caps_calloc(1, ROW, MALLOC_CAP_SPIRAM);
    for (int y = H - 1; ok && row && y >= 0; y--) {
        const uint8_t *s = rgb + y * W * 3;
        for (int x = 0; x < W; x++) {  // BMP stores B, G, R
            row[x * 3] = s[x * 3 + 2];
            row[x * 3 + 1] = s[x * 3 + 1];
            row[x * 3 + 2] = s[x * 3];
        }
        ok = fwrite(row, 1, ROW, f) == ROW;
    }
    free(row);
    ok = (fclose(f) == 0) && ok && row;
    return ok;
}

/* ---------- feedback: white flash and a short note ---------- */

static void flash_done(lv_anim_t *a) { lv_obj_delete((lv_obj_t *)a->var); }
static void flash_opa(void *o, int32_t v) { lv_obj_set_style_bg_opa((lv_obj_t *)o, (lv_opa_t)v, 0); }

static void flash(void)
{
    lv_obj_t *o = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(o, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_values(&a, 230, 0);
    lv_anim_set_duration(&a, 320);
    lv_anim_set_exec_cb(&a, flash_opa);
    lv_anim_set_completed_cb(&a, flash_done);
    lv_anim_start(&a);
}

#define SHOT_LOCK_MS 2000  // the longest wait for the display lock

uint8_t *screenshot_capture(void)
{
    // 16-byte aligned: the JPEG encoder needs it on the ESP32-S3
    uint8_t *rgb = heap_caps_aligned_calloc(16, 1, W * H * 3, MALLOC_CAP_SPIRAM);
    if (!rgb) return NULL;
    // not for ever: a display lock held too long (seen once: a 20 s wait) must not hold the web
    // server - the caller gets an error and can try again
    if (!bsp_display_lock(SHOT_LOCK_MS)) {
        ESP_LOGW(TAG, "display busy for %d ms: no screenshot", SHOT_LOCK_MS);
        free(rgb);
        return NULL;
    }
    blend(rgb, lv_layer_bottom());   // background picture, clouds, plane
    blend(rgb, lv_screen_active());  // face / desktop / app
    blend(rgb, lv_layer_top());      // messages and dialogs on top
    bsp_display_unlock();
    return rgb;
}

bool screenshot_take(void)
{
    // 1. capture what is on the screen now (before any flash or note)
    uint8_t *rgb = screenshot_capture();
    if (!rgb) return false;
    bsp_display_lock(0);
    flash();
    bsp_display_unlock();
    alert_shutter();                 // shutter sound (~0.2 s) while the flash fades

    // 2. file name from the clock: DDMMYYYYHHMMSS.bmp
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char path[96];
    bool ok = false;
    if (storage_mount(VOL_SD)) {
        mkdir(STORAGE_SD_ROOT "/screenshots", 0775);
        snprintf(path, sizeof(path), STORAGE_SD_ROOT "/screenshots/%02d%02d%04d%02d%02d%02d.bmp", tm.tm_mday,
                 tm.tm_mon + 1, tm.tm_year + 1900, tm.tm_hour, tm.tm_min, tm.tm_sec);
        ok = write_bmp(path, rgb);
        ESP_LOGI(TAG, "%s %s", path, ok ? "saved" : "NOT saved");
    } else {
        ESP_LOGW(TAG, "no SD card");
    }
    free(rgb);

    bsp_display_lock(0);
    ui_toast(ok ? LV_SYMBOL_IMAGE "  Screenshot saved" : LV_SYMBOL_WARNING "  No SD card");
    bsp_display_unlock();
    return ok;
}

#define JPEG_QUALITY 80
#define JPEG_OUT_MAX (256 * 1024)  // far above a real watch screen (~40-80 KB)

bool screenshot_jpeg(uint8_t **out, size_t *len)
{
    *out = NULL;
    *len = 0;
    uint8_t *rgb = screenshot_capture();
    if (!rgb) return false;
    uint8_t *jpg = heap_caps_malloc(JPEG_OUT_MAX, MALLOC_CAP_SPIRAM);
    jpeg_enc_config_t cfg = DEFAULT_JPEG_ENC_CONFIG();
    cfg.width = W;
    cfg.height = H;
    cfg.src_type = JPEG_PIXEL_FORMAT_RGB888;
    cfg.subsampling = JPEG_SUBSAMPLE_444;  // keep thin coloured text sharp
    cfg.quality = JPEG_QUALITY;
    jpeg_enc_handle_t enc = NULL;
    int n = 0;
    jpeg_error_t e = JPEG_ERR_NO_MEM;
    if (jpg && (e = jpeg_enc_open(&cfg, &enc)) == JPEG_ERR_OK) {
        e = jpeg_enc_process(enc, rgb, W * H * 3, jpg, JPEG_OUT_MAX, &n);
        jpeg_enc_close(enc);
    }
    free(rgb);
    if (e != JPEG_ERR_OK || n <= 0) {
        ESP_LOGW(TAG, "JPEG failed (%d)", (int)e);
        free(jpg);
        return false;
    }
    ESP_LOGI(TAG, "JPEG %d bytes", n);
    *out = jpg;
    *len = (size_t)n;
    return true;
}
