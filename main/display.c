#include "display.h"

#include "esp_err.h"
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

lv_display_t *display_start(bool dark)
{
    const lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_ERROR_CHECK(lvgl_port_init(&port_cfg));

    const bsp_display_config_t dcfg = {
        .max_transfer_sz = BSP_LCD_H_RES * BUF_LINES * 2,
    };
    ESP_ERROR_CHECK(bsp_display_new(&dcfg, &s_panel, &s_io));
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
    lv_display_t *disp = lvgl_port_add_disp(&disp_cfg);
    if (!disp) {
        ESP_LOGE(TAG, "lvgl_port_add_disp failed");
        return NULL;
    }
    lv_display_add_event_cb(disp, rounder_cb, LV_EVENT_INVALIDATE_AREA, NULL);

    esp_lcd_touch_handle_t tp = NULL;
    ESP_ERROR_CHECK(bsp_touch_new(NULL, &tp));
    const lvgl_port_touch_cfg_t tcfg = {.disp = disp, .handle = tp};
    lvgl_port_add_touch(&tcfg);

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
