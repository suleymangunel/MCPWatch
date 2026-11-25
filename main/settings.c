#include "settings.h"

#include <stdlib.h>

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

/* ---------- one-time migration from the legacy namespace ---------- */

#define LEGACY_NVS_NS "saat"   // legacy namespace (Turkish for "watch"), read once for migration
#define MIGRATED_KEY  "migrated"

static bool copy_entry(nvs_handle_t src, nvs_handle_t dst, const nvs_entry_info_t *e)
{
    const char *k = e->key;
    esp_err_t err = ESP_FAIL;
    switch (e->type) {
    case NVS_TYPE_U8:  { uint8_t v;  if ((err = nvs_get_u8(src, k, &v)) == ESP_OK) err = nvs_set_u8(dst, k, v); break; }
    case NVS_TYPE_I8:  { int8_t v;   if ((err = nvs_get_i8(src, k, &v)) == ESP_OK) err = nvs_set_i8(dst, k, v); break; }
    case NVS_TYPE_U16: { uint16_t v; if ((err = nvs_get_u16(src, k, &v)) == ESP_OK) err = nvs_set_u16(dst, k, v); break; }
    case NVS_TYPE_I16: { int16_t v;  if ((err = nvs_get_i16(src, k, &v)) == ESP_OK) err = nvs_set_i16(dst, k, v); break; }
    case NVS_TYPE_U32: { uint32_t v; if ((err = nvs_get_u32(src, k, &v)) == ESP_OK) err = nvs_set_u32(dst, k, v); break; }
    case NVS_TYPE_I32: { int32_t v;  if ((err = nvs_get_i32(src, k, &v)) == ESP_OK) err = nvs_set_i32(dst, k, v); break; }
    case NVS_TYPE_U64: { uint64_t v; if ((err = nvs_get_u64(src, k, &v)) == ESP_OK) err = nvs_set_u64(dst, k, v); break; }
    case NVS_TYPE_I64: { int64_t v;  if ((err = nvs_get_i64(src, k, &v)) == ESP_OK) err = nvs_set_i64(dst, k, v); break; }
    case NVS_TYPE_STR:
    case NVS_TYPE_BLOB: {
        bool str = e->type == NVS_TYPE_STR;
        size_t len = 0;
        err = str ? nvs_get_str(src, k, NULL, &len) : nvs_get_blob(src, k, NULL, &len);
        if (err != ESP_OK) break;
        void *buf = malloc(len ? len : 1);
        if (!buf) { err = ESP_ERR_NO_MEM; break; }
        err = str ? nvs_get_str(src, k, buf, &len) : nvs_get_blob(src, k, buf, &len);
        if (err == ESP_OK) err = str ? nvs_set_str(dst, k, buf) : nvs_set_blob(dst, k, buf, len);
        free(buf);
        break;
    }
    default:
        break;
    }
    if (err != ESP_OK) ESP_LOGE(TAG, "migrate %s: %s", k, esp_err_to_name(err));
    return err == ESP_OK;
}

// Copies every entry of the legacy namespace into SETTINGS_NVS_NS, writes MIGRATED_KEY last
// (a power cut before that simply repeats the copy on the next boot), then erases the legacy
// namespace. A watch with no legacy data is only marked as migrated.
static void migrate_legacy_ns(void)
{
    nvs_handle_t dst, src;
    if (nvs_open(NS, NVS_READWRITE, &dst) != ESP_OK) return;
    uint8_t done = 0;
    bool migrated = nvs_get_u8(dst, MIGRATED_KEY, &done) == ESP_OK;
    nvs_iterator_t probe = NULL;  // legacy entries left? (an erased namespace keeps only its name)
    bool legacy = nvs_entry_find(NVS_DEFAULT_PART_NAME, LEGACY_NVS_NS, NVS_TYPE_ANY, &probe) == ESP_OK;
    nvs_release_iterator(probe);

    if (!migrated) {
        int n = 0;
        bool ok = true;
        if (legacy && nvs_open(LEGACY_NVS_NS, NVS_READONLY, &src) == ESP_OK) {
            nvs_iterator_t it = NULL;
            esp_err_t err = nvs_entry_find(NVS_DEFAULT_PART_NAME, LEGACY_NVS_NS, NVS_TYPE_ANY, &it);
            while (err == ESP_OK) {
                nvs_entry_info_t info;
                nvs_entry_info(it, &info);
                if (copy_entry(src, dst, &info)) n++;
                else ok = false;
                err = nvs_entry_next(&it);
            }
            nvs_release_iterator(it);
            nvs_close(src);
        }
        if (ok) ok = nvs_set_u8(dst, MIGRATED_KEY, 1) == ESP_OK;
        if (ok) ok = nvs_commit(dst) == ESP_OK;
        ESP_LOGW(TAG, "NVS migration \"%s\" -> \"%s\": %d entries%s", LEGACY_NVS_NS, NS, n,
                 ok ? "" : " - FAILED, retried on next boot");
        migrated = ok;
    }
    nvs_close(dst);

    if (migrated && legacy && nvs_open(LEGACY_NVS_NS, NVS_READWRITE, &src) == ESP_OK) {
        if (nvs_erase_all(src) == ESP_OK && nvs_commit(src) == ESP_OK)
            ESP_LOGW(TAG, "legacy NVS namespace \"%s\" erased", LEGACY_NVS_NS);
        nvs_close(src);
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
    migrate_legacy_ns();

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
