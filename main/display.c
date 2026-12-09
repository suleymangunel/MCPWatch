#include "display.h"

#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "bsp/touch.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "display";

#define BUF_LINES        50
#define TOUCH_I2C_ADDR   0x38
#define FT_REG_PWR_MODE  0xA5
#define FT_PWR_HIBERNATE 0x03

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_io;
static lv_indev_t *s_touch;  // LVGL touch input, removed again before the touch chip hibernates

// CO5300 needs even start / odd end coordinates
static void rounder_cb(lv_event_t *e)
{
    lv_area_t *a = (lv_area_t *)lv_event_get_param(e);
    a->x1 = (a->x1 >> 1) << 1;
    a->y1 = (a->y1 >> 1) << 1;
    a->x2 = ((a->x2 >> 1) << 1) + 1;
    a->y2 = ((a->y2 >> 1) << 1) + 1;
}

static void panel_cmd(uint8_t cmd);

// After deep sleep the panel memory holds leftovers (mostly white) and the init
// sequence switches the panel on at once: fill it with black first, so a wake-up
// shows black until LVGL draws the first frame. Runs before LVGL owns the panel.
static void panel_clear_black(void)
{
    const int lines = 16;  // even: the CO5300 wants even start rows
    size_t n = BSP_LCD_H_RES * lines * 2;
    uint8_t *buf = heap_caps_calloc(1, n, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf) return;
    for (int y = 0; y < BSP_LCD_V_RES; y += lines) {
        int y2 = y + lines > BSP_LCD_V_RES ? BSP_LCD_V_RES : y + lines;
        esp_lcd_panel_draw_bitmap(s_panel, 0, y, BSP_LCD_H_RES, y2, buf);
    }
    panel_cmd(0x00);  // NOP: a command waits until the queued pixel transfers are done
    free(buf);
}

lv_display_t *display_start(bool dark)
{
    const lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_ERROR_CHECK(lvgl_port_init(&port_cfg));

    const bsp_display_config_t dcfg = {
        .max_transfer_sz = BSP_LCD_H_RES * BUF_LINES * 2,
    };
    ESP_ERROR_CHECK(bsp_display_new(&dcfg, &s_panel, &s_io));
    panel_cmd(0x28);      // DISPOFF while the panel memory is cleared
    panel_clear_black();
    if (!dark) panel_cmd(0x29);  // DISPON: as before, the panel is on from here (now black)
    if (dark) {
        // the panel's init sequence sets full brightness and switches it on: dark at
        // once (no LVGL yet, so the commands need no lock) - a timed wake-up must not
        // light the screen
        bsp_display_brightness_set(0);
        panel_cmd(0x28);  // DISPOFF
    }

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = s_io,
        .panel_handle = s_panel,
        .buffer_size = BSP_LCD_H_RES * BUF_LINES,
        .double_buffer = true,
        .hres = BSP_LCD_H_RES,
        .vres = BSP_LCD_V_RES,
        .monochrome = false,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .rotation = {.swap_xy = false, .mirror_x = false, .mirror_y = false},
        .flags = {.buff_dma = true, .swap_bytes = true},
    };
    // LVGL's first, empty screen uses the light default theme (white) and is drawn
    // at once, while ui_init() is still building the UI: make it black before the
    // LVGL task can draw it (the lock is recursive, lvgl_port_add_disp takes it too)
    lvgl_port_lock(0);
    lv_display_t *disp = lvgl_port_add_disp(&disp_cfg);
    if (disp) {
        lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
        lv_obj_set_style_bg_opa(lv_screen_active(), LV_OPA_COVER, 0);
    }
    lvgl_port_unlock();
    if (!disp) {
        ESP_LOGE(TAG, "lvgl_port_add_disp failed");
        return NULL;
    }
    lv_display_add_event_cb(disp, rounder_cb, LV_EVENT_INVALIDATE_AREA, NULL);

    esp_lcd_touch_handle_t tp = NULL;
    ESP_ERROR_CHECK(bsp_touch_new(NULL, &tp));
    const lvgl_port_touch_cfg_t tcfg = {.disp = disp, .handle = tp};
    s_touch = lvgl_port_add_touch(&tcfg);

    if (!dark) ESP_ERROR_CHECK(bsp_display_brightness_init());  // dark: ui_screen_on() sets it later
    return disp;
}

static void panel_cmd(uint8_t cmd)
{
    // QSPI write-command framing used by the SH8601/CO5300 driver
    uint32_t lcd_cmd = (0x02u << 24) | ((uint32_t)cmd << 8);
    esp_lcd_panel_io_tx_param(s_io, lcd_cmd, NULL, 0);
}

// call with the LVGL lock held (or from the LVGL task)
void display_panel_on(bool on)
{
    if (s_io) {
        panel_cmd(on ? 0x29 : 0x28);
    }
}

// Panel commands share esp_lcd's SPI transaction counter with LVGL's flushes;
// that counter is not thread-safe, so commands are only sent while holding the
// LVGL lock (measured: brightness changes during the 20 fps radar flushes hung
// LVGL in wait_for_flushing -> task watchdog, white screen).
void display_sleep(void)
{
    bsp_display_lock(0);
    // Take the touch input away from LVGL before the FT3168 hibernates: lvgl_port_stop() only
    // sets a flag, and the hibernate command can pulse the touch INT line - the LVGL task then
    // woke, read the sleeping chip (no ACK, ESP_ERR_INVALID_RESPONSE) and esp_lvgl_port's
    // ESP_ERROR_CHECK aborted: a panic reboot ~15 s after timed wake-ups on battery (core dump,
    // 2026-12-09)
    if (s_touch) {
        lvgl_port_remove_touch(s_touch);  // also unregisters the touch interrupt callback
        s_touch = NULL;
    }
    lvgl_port_stop();
    bsp_display_brightness_set(0);
    if (s_io) {
        panel_cmd(0x28);  // DISPOFF
        panel_cmd(0x10);  // SLPIN
        vTaskDelay(pdMS_TO_TICKS(120));
    }
    bsp_display_unlock();

    // FT3168 hibernate; it is reset by its RST pin on the next boot
    i2c_master_dev_handle_t tdev = NULL;
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = TOUCH_I2C_ADDR,
        .scl_speed_hz = 400000,
    };
    if (i2c_master_bus_add_device(bsp_i2c_get_handle(), &cfg, &tdev) == ESP_OK) {
        uint8_t buf[2] = {FT_REG_PWR_MODE, FT_PWR_HIBERNATE};
        i2c_master_transmit(tdev, buf, 2, 50);
        i2c_master_bus_rm_device(tdev);
    }
}
