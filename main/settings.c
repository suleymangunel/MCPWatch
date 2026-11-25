#include "settings.h"

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "wrist_wake.h"

static const char *TAG = "settings";
static const char *NS = SETTINGS_NVS_NS;

static wrist_gesture_t s_gesture = WRIST_GESTURE_RAISE;
static uint8_t s_brightness = 60;
static uint16_t s_sleep_s = 15;
static bool s_wifi = false;
static bool s_bt = false;

static void save_u8(const char *key, uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, key, v);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void save_u16(const char *key, uint16_t v)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u16(h, key, v);
        nvs_commit(h);
        nvs_close(h);
    }
}

void settings_load(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        uint8_t v;
        uint16_t w;
        if (nvs_get_u8(h, "gesture", &v) == ESP_OK && v <= WRIST_GESTURE_DOUBLE_SHAKE) {
            s_gesture = (wrist_gesture_t)v;
        }
        if (nvs_get_u8(h, "bright", &v) == ESP_OK && v >= 10 && v <= 100) {
            s_brightness = v;
        }
        if (nvs_get_u16(h, "sleep_s", &w) == ESP_OK && w >= 5 && w <= 600) {
            s_sleep_s = w;
        }
        if (nvs_get_u8(h, "wifi", &v) == ESP_OK) {
            s_wifi = v;
        }
        if (nvs_get_u8(h, "bt", &v) == ESP_OK) {
            s_bt = v;
        }
        nvs_close(h);
    }
    ESP_LOGI(TAG, "gesture %d, brightness %u%%, sleep %us, wifi %d, bt %d", s_gesture,
             s_brightness, s_sleep_s, s_wifi, s_bt);
}

wrist_gesture_t settings_get_gesture(void) { return s_gesture; }
void settings_set_gesture(wrist_gesture_t g)
{
    if (g == s_gesture) {
        return;
    }
    s_gesture = g;
    wrist_wake_set_gesture(g);  // threshold for the next sleep
    save_u8("gesture", (uint8_t)g);
}

uint8_t settings_get_brightness(void) { return s_brightness; }
void settings_set_brightness(uint8_t pct)
{
    if (pct < 10) pct = 10;
    if (pct > 100) pct = 100;
    if (pct != s_brightness) {
        s_brightness = pct;
        save_u8("bright", pct);
    }
}

uint16_t settings_get_sleep_s(void) { return s_sleep_s; }
void settings_set_sleep_s(uint16_t s)
{
    if (s != s_sleep_s) {
        s_sleep_s = s;
        save_u16("sleep_s", s);
    }
}

bool settings_get_wifi(void) { return s_wifi; }
void settings_set_wifi(bool on)
{
    if (on != s_wifi) {
        s_wifi = on;
        save_u8("wifi", on);
    }
}

bool settings_get_bt(void) { return s_bt; }
void settings_set_bt(bool on)
{
    if (on != s_bt) {
        s_bt = on;
        save_u8("bt", on);
    }
}

bool settings_get_flag(const char *key)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, key, &v);
        nvs_close(h);
    }
    return v;
}

void settings_set_flag(const char *key, bool v)
{
    save_u8(key, v);
}

int32_t settings_get_i32(const char *key, int32_t def)
{
    nvs_handle_t h;
    int32_t v = def;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_i32(h, key, &v) != ESP_OK) v = def;
        nvs_close(h);
    }
    return v;
}

void settings_set_i32(const char *key, int32_t v)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i32(h, key, v);
        nvs_commit(h);
        nvs_close(h);
    }
}
