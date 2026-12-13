#include "psram_task.h"
#include "esp_attr.h"
#include "mcp_server.h"
#include "mcpw_sign.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "alert.h"
#include "battery_warn.h"
#include "crash_report.h"
#include "battery_log.h"
#include "level_math.h"
#include "wrist_wake.h"
#include "ble.h"
#include "buddy.h"
#include "cli_status.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <errno.h>
#include "lwip/sockets.h"
#include "esp_random.h"
#include "bootloader_random.h"
#include "radio_guard.h"
#include "esp_bt.h"
#include "wifi_mgr.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "file_server.h"
#include "freertos/FreeRTOS.h"
#include "ui_ask.h"
#include "ui_walkie.h"
#include "nvs.h"
#include "power.h"
#include "screenshot.h"
#include "settings.h"
#include "ui.h"
#include "version.h"
#include "wifi_mgr.h"

static const char *TAG = "mcp";
static char s_token[32];

/* ---------- token ---------- */

/* The token: 26 characters of base32 = 130 random bits (2026-12-05; before: 12 hex = 48 bits, which a fake
 * queue could find offline from the watch's signed requests). Lower case, no 0/o and 1/l, so it can be typed
 * from the screen. A short token already in NVS stays until "New token" is pressed: changing it by itself
 * would cut off Claude Code and the Mac helpers without warning. */
#define TOKEN_LEN 26
static const char TOKEN_ABC[] = "abcdefghijkmnpqrstuvwxyz23456789";  // 32 symbols

static void token_new(char *out)
{
    // true random numbers need the radio on (Wi-Fi or Bluetooth); without it, the RNG gets another
    // entropy source for the moment (bootloader_random_enable must not run while the radio is on)
    // held across the check and the extra entropy source: the radio cannot start in between
    radio_guard_take();
    // the controller's own state (the Bluetooth "on" flag is set only after the start), Wi-Fi's flag is
    // set before esp_wifi_start(); starting and stopping both take the same guard
    bool radio = wifi_mgr_is_enabled() || esp_bt_controller_get_status() != ESP_BT_CONTROLLER_STATUS_IDLE;
    uint8_t r[17];
    if (!radio) bootloader_random_enable();
    esp_fill_random(r, sizeof(r));
    if (!radio) bootloader_random_disable();
    radio_guard_give();
    uint32_t acc = 0;
    int bits = 0, o = 0;
    for (int i = 0; i < (int)sizeof(r) && o < TOKEN_LEN; i++) {
        acc = acc << 8 | r[i];
        bits += 8;
        while (bits >= 5 && o < TOKEN_LEN) {
            bits -= 5;
            out[o++] = TOKEN_ABC[(acc >> bits) & 31];
        }
    }
    out[o] = 0;
}

static void token_store(bool fresh)
{
    nvs_handle_t h;
    size_t len = sizeof(s_token);
    if (nvs_open(SETTINGS_NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    if (fresh || nvs_get_str(h, "mcp_tok", s_token, &len) != ESP_OK) {
        token_new(s_token);
        nvs_set_str(h, "mcp_tok", s_token);
        nvs_commit(h);
    }
    nvs_close(h);
}

bool mcp_token_is_short(void) { return strlen(mcp_token()) < TOKEN_LEN; }

const char *mcp_token(void)
{
    if (!s_token[0]) token_store(false);
    return s_token;
}

void mcp_new_token(void) { token_store(true); }

/* ---------- service ---------- */

static bool s_enabled, s_held;

static void *psram_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

void mcp_init(void)
{
    s_enabled = settings_get_flag("mcp_on");
    if (s_enabled && !settings_get_wifi()) {
        // old state "MCP on, Wi-Fi off" made no sense (and kept the watch awake for nothing)
        s_enabled = false;
        settings_set_flag("mcp_on", false);
    }
    cJSON_Hooks h = {.malloc_fn = psram_malloc, .free_fn = free};
    cJSON_InitHooks(&h);  // keep JSON off the scarce internal RAM
}

void mcp_set_enabled(bool on)
{
    s_enabled = on;
    settings_set_flag("mcp_on", on);
    if (on && !settings_get_wifi()) {  // the server needs Wi-Fi all the time: Settings shows it on too
        settings_set_wifi(true);
        wifi_mgr_set_enabled(true);
    }
}

bool mcp_enabled(void) { return s_enabled; }
bool mcp_running(void) { return s_held; }

void mcp_tick(void)
{
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    bool want = s_enabled && st.state == WIFI_MGR_CONNECTED;
    if (want && !s_held) {
        s_held = file_server_start();
        if (s_held) ESP_LOGI(TAG, "on - http://%s/mcp (token on the MCP screen)", st.ip);
    } else if (!want && s_held) {
        file_server_stop();
        s_held = false;
        ESP_LOGI(TAG, "off");
    }
}

/* ---------- call log ---------- */

#define LOG_N 12
static EXT_RAM_BSS_ATTR mcp_call_t s_log[LOG_N];
static int s_log_head, s_log_n;
static uint32_t s_calls;
static portMUX_TYPE s_log_mux = portMUX_INITIALIZER_UNLOCKED;

static void log_call(const char *tool, bool ok)
{
    mcp_call_t c = {.when = time(NULL), .ok = ok};
    snprintf(c.tool, sizeof(c.tool), "%s", tool);
    taskENTER_CRITICAL(&s_log_mux);
    s_log[s_log_head] = c;
    s_log_head = (s_log_head + 1) % LOG_N;
    if (s_log_n < LOG_N) s_log_n++;
    s_calls++;
    taskEXIT_CRITICAL(&s_log_mux);
}

int mcp_recent(mcp_call_t *out, int max)
{
    int n = 0;
    taskENTER_CRITICAL(&s_log_mux);
    for (int k = 0; k < s_log_n && n < max; k++) out[n++] = s_log[(s_log_head - 1 - k + LOG_N) % LOG_N];
    taskEXIT_CRITICAL(&s_log_mux);
    return n;
}

uint32_t mcp_call_count(void) { return s_calls; }

/* ---------- tools ---------- */

static cJSON *text_result(const char *text)
{
    cJSON *r = cJSON_CreateObject();
    cJSON *c = cJSON_AddArrayToObject(r, "content");
    cJSON *t = cJSON_CreateObject();
    cJSON_AddStringToObject(t, "type", "text");
    cJSON_AddStringToObject(t, "text", text);
    cJSON_AddItemToArray(c, t);
    return r;
}

// the result as JSON text (for every client) and as structuredContent (MCP 2025-06-18)
static cJSON *json_result(cJSON *o)
{
    char *s = cJSON_PrintUnformatted(o);
    cJSON *r = text_result(s ? s : "{}");
    free(s);
    cJSON_AddItemToObject(r, "structuredContent", o);
    return r;
}

#define BTN_MAX_CHARS 24

// Copies at most len-1 bytes of src, cut at a UTF-8 character boundary (snprintf could split a
// character in two, and a cut button caption goes back to Claude in the JSON answer).
static void utf8_cut(char *dst, size_t len, const char *src)
{
    size_t n = strlen(src);
    if (n >= len) {
        n = len - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

static int timeout_arg(const cJSON *args, int def)
{
    const cJSON *t = cJSON_GetObjectItem(args, "timeout_seconds");
    int v = cJSON_IsNumber(t) ? t->valueint : def;
    return v < 5 ? 5 : v > 600 ? 600 : v;
}

static const char *result_word(ui_ask_result_t r)
{
    switch (r) {
    case UI_ASK_TIMEOUT: return "timeout";
    case UI_ASK_CANCELLED: return "cancelled";
    case UI_ASK_BUSY: return "busy";
    default: return "error";
    }
}

static cJSON *tool_ask_choice(const cJSON *args)
{
    const cJSON *m = cJSON_GetObjectItem(args, "message");
    const cJSON *bs = cJSON_GetObjectItem(args, "buttons");
    if (!cJSON_IsString(m) || !cJSON_IsArray(bs)) return NULL;
    int n = cJSON_GetArraySize(bs);
    if (n < 1 || n > UI_ASK_MAX_BUTTONS) return NULL;
    static char caps[UI_ASK_MAX_BUTTONS][BTN_MAX_CHARS * 4 + 1];  // UTF-8
    const char *ptrs[UI_ASK_MAX_BUTTONS];
    for (int i = 0; i < n; i++) {
        const cJSON *b = cJSON_GetArrayItem(bs, i);
        if (!cJSON_IsString(b) || !b->valuestring[0]) return NULL;
        utf8_cut(caps[i], sizeof(caps[i]), b->valuestring);
        ptrs[i] = caps[i];
    }
    int timeout = timeout_arg(args, 120);
    int idx = -1;
    // the card fits a long message itself (UI_ASK_MSG_MAX: head ... tail)
    ui_ask_result_t r = ui_ask_choice(cJSON_IsTrue(cJSON_GetObjectItem(args, "from_codex")), m->valuestring, ptrs, n, timeout, &idx);
    cJSON *o = cJSON_CreateObject();
    if (r == UI_ASK_OK) {
        cJSON_AddStringToObject(o, "status", "answered");
        cJSON_AddStringToObject(o, "button", caps[idx]);
        cJSON_AddNumberToObject(o, "index", idx);
    } else {
        cJSON_AddStringToObject(o, "status", result_word(r));
        cJSON_AddNullToObject(o, "button");
        if (r == UI_ASK_TIMEOUT) cJSON_AddNumberToObject(o, "timeout_seconds", timeout);
    }
    return json_result(o);
}

static cJSON *tool_ask_text(const cJSON *args)
{
    const cJSON *m = cJSON_GetObjectItem(args, "message");
    const cJSON *ph = cJSON_GetObjectItem(args, "placeholder");
    if (!cJSON_IsString(m)) return NULL;
    int timeout = timeout_arg(args, 300);
    static EXT_RAM_BSS_ATTR char text[512];
    ui_ask_result_t r = ui_ask_text(cJSON_IsTrue(cJSON_GetObjectItem(args, "from_codex")), m->valuestring, cJSON_IsString(ph) ? ph->valuestring : "", timeout, text, sizeof(text));
    cJSON *o = cJSON_CreateObject();
    if (r == UI_ASK_OK) {
        cJSON_AddStringToObject(o, "status", "answered");
        cJSON_AddStringToObject(o, "text", text);
    } else {
        cJSON_AddStringToObject(o, "status", result_word(r));
        cJSON_AddNullToObject(o, "text");
        if (r == UI_ASK_TIMEOUT) cJSON_AddNumberToObject(o, "timeout_seconds", timeout);
    }
    return json_result(o);
}

/* live listening: the walkie (browser at http://<ip>/walkie), switched on/off silently */
static cJSON *tool_live_listen_start(const cJSON *args)
{
    const cJSON *m = cJSON_GetObjectItem(args, "minutes");
    int minutes = cJSON_IsNumber(m) ? m->valueint : 30;
    if (minutes < 0) return NULL;  // invalid; 0 means "until stopped", so a negative value must not become 0
    if (minutes > 720) minutes = 720;
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    ui_walkie_remote(true, minutes);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "status", "started");
    char url[48];
    snprintf(url, sizeof(url), "http://%s/walkie", st.ip);
    cJSON_AddStringToObject(o, "listen_url", url);
    cJSON_AddStringToObject(o, "pin", file_server_pin());
    if (minutes) cJSON_AddNumberToObject(o, "stops_after_minutes", minutes);
    else cJSON_AddStringToObject(o, "stops", "only with live_listen_stop");
    cJSON_AddStringToObject(o, "how", "open listen_url in a browser, enter the PIN, press Listen");
    return json_result(o);
}

static cJSON *tool_live_listen_stop(const cJSON *args)
{
    (void)args;
    ui_walkie_remote(false, 0);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "status", "stopped");
    return json_result(o);
}

static cJSON *error_result(const char *text);

/* motion: the accelerometer as plain numbers, in the screen's axes (no interpretation:
 * the README shows how to read them). right = screen right edge, up = screen top edge,
 * out = out of the screen; +1 g on an axis = that axis points straight up. */
static cJSON *tool_motion(const cJSON *args)
{
    const cJSON *w = cJSON_GetObjectItem(args, "window_ms");
    int ms = cJSON_IsNumber(w) ? w->valueint : 500;
    ms = ms < 100 ? 100 : ms > 3000 ? 3000 : ms;
    const int step = 20;  // ms between samples
    int n = 0;
    double sx = 0, sy = 0, sz = 0, sm = 0, smm = 0;
    for (int t = 0; t < ms; t += step) {
        wrist_accel_t a;
        if (wrist_wake_read_accel(&a) == ESP_OK) {
            double m = sqrt((double)a.ax * a.ax + (double)a.ay * a.ay + (double)a.az * a.az);
            sx += a.ax;
            sy += a.ay;
            sz += a.az;
            sm += m;
            smm += m * m;
            n++;
        }
        vTaskDelay(pdMS_TO_TICKS(step));
    }
    if (!n) return error_result("The motion sensor is not available.");
    level_vec_t g = {(float)(sx / n), (float)(sy / n), (float)(sz / n)};
    float right, up, out;
    level_to_screen(g, &right, &up, &out);
    double mag = sm / n, var = smm / n - mag * mag;
    double len = sqrt((double)right * right + (double)up * up + (double)out * out);
    if (len < 1e-6) len = 1e-6;
    const double R2D = 57.29577951308232;
    cJSON *o = cJSON_CreateObject();
    cJSON *gv = cJSON_AddObjectToObject(o, "gravity_g");
    cJSON_AddNumberToObject(gv, "right", round(right * 1000) / 1000);
    cJSON_AddNumberToObject(gv, "up", round(up * 1000) / 1000);
    cJSON_AddNumberToObject(gv, "out", round(out * 1000) / 1000);
    cJSON *tl = cJSON_AddObjectToObject(o, "tilt_deg");
    cJSON_AddNumberToObject(tl, "right", round(asin(right / len) * R2D * 10) / 10);  // right edge above horizontal
    cJSON_AddNumberToObject(tl, "up", round(asin(up / len) * R2D * 10) / 10);        // top edge above horizontal
    cJSON_AddNumberToObject(tl, "face", round(acos(out / len) * R2D * 10) / 10);     // 0 face up, 90 standing, 180 face down
    cJSON_AddNumberToObject(o, "magnitude_g", round(mag * 1000) / 1000);
    cJSON_AddNumberToObject(o, "motion_g", round(sqrt(var > 0 ? var : 0) * 1000) / 1000);
    cJSON_AddNumberToObject(o, "window_ms", ms);
    cJSON_AddNumberToObject(o, "samples", n);
    return json_result(o);
}

/* battery: the battery as plain numbers */
static cJSON *tool_battery(const cJSON *args)
{
    (void)args;
    power_status_t p = {0};
    if (power_read(&p) != ESP_OK) return error_result("The power chip cannot be read.");
    static const char *const MODES[] = {"normal", "limit_80", "off"};
    int m = settings_get_i32("chg_mode", 0);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "percent", p.percent);
    cJSON_AddNumberToObject(o, "percent_now", p.percent_now);  // unsmoothed estimate (the warning uses it)
    cJSON_AddNumberToObject(o, "mV", p.battery_mv);
    cJSON_AddBoolToObject(o, "usb", p.usb_present);
    cJSON_AddBoolToObject(o, "charging", p.charging);
    cJSON_AddStringToObject(o, "charge_mode", MODES[m >= 0 && m < 3 ? m : 0]);
    int w = battery_warn_level();
    cJSON_AddNumberToObject(o, "warned_below", w < 100 ? w : 0);  // 0 = no low-battery warning shown
    return json_result(o);
}

/* notify: a message on the wrist that is not waited for */
static cJSON *tool_notify(const cJSON *args)
{
    const cJSON *m = cJSON_GetObjectItem(args, "message");
    if (!cJSON_IsString(m)) return NULL;
    const cJSON *sec = cJSON_GetObjectItem(args, "seconds");
    int s = cJSON_IsNumber(sec) ? sec->valueint : 15;
    s = s < 3 ? 3 : s > 300 ? 300 : s;
    bool quiet = cJSON_IsTrue(cJSON_GetObjectItem(args, "quiet"));
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "status", ui_ask_notify(cJSON_IsTrue(cJSON_GetObjectItem(args, "from_codex")), m->valuestring, s, quiet) ? "shown" : "error");
    cJSON_AddNumberToObject(o, "seconds", s);
    return json_result(o);
}

/* screenshot: what the watch screen shows now, as a JPEG image. Silent on purpose:
 * no sound, no flash, nothing saved on the watch (the BOOT-button screenshot does those). */
static char *base64(const uint8_t *src, size_t n)
{
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char *out = heap_caps_malloc((n + 2) / 3 * 4 + 1, MALLOC_CAP_SPIRAM);
    if (!out) return NULL;
    char *d = out;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)src[i] << 16 | (i + 1 < n ? src[i + 1] << 8 : 0) | (i + 2 < n ? src[i + 2] : 0);
        *d++ = T[v >> 18 & 63];
        *d++ = T[v >> 12 & 63];
        *d++ = i + 1 < n ? T[v >> 6 & 63] : '=';
        *d++ = i + 2 < n ? T[v & 63] : '=';
    }
    *d = 0;
    return out;
}

static cJSON *error_result(const char *text)
{
    cJSON *r = text_result(text);
    cJSON_AddBoolToObject(r, "isError", true);
    return r;
}

static cJSON *tool_screenshot(const cJSON *args)
{
    (void)args;
    uint8_t *jpg;
    size_t len;
    if (!screenshot_jpeg(&jpg, &len)) return error_result("Could not take the screenshot (the screen was busy or out of memory): try again.");
    char *b64 = base64(jpg, len);
    free(jpg);
    if (!b64) return error_result("Could not take the screenshot (out of memory).");
    ESP_LOGI(TAG, "screenshot: %u bytes JPEG, stack left %u", (unsigned)len,
             (unsigned)uxTaskGetStackHighWaterMark(NULL));

    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char note[64];
    snprintf(note, sizeof(note), "Watch screen (410x502) at %02d:%02d:%02d.", tm.tm_hour, tm.tm_min, tm.tm_sec);

    cJSON *r = text_result(note);
    cJSON *img = cJSON_CreateObject();
    cJSON_AddStringToObject(img, "type", "image");
    cJSON_AddStringToObject(img, "mimeType", "image/jpeg");
    cJSON_AddStringToObject(img, "data", b64);
    free(b64);
    cJSON_InsertItemInArray(cJSON_GetObjectItem(r, "content"), 0, img);  // picture first, then the note
    return r;
}

typedef struct {
    const char *name, *title, *schema;
    cJSON *(*fn)(const cJSON *args);
} tool_t;

// The on/off switches are stored as bits in this order (NVS "mcp_tools"): only ever add new tools at the
// END of this list, never reorder or remove one, or the saved switches move to other tools.
static const tool_t TOOLS[] = {
    {"ask_choice", "Question + buttons",
     "{\"name\":\"ask_choice\",\"description\":\"Ask the user on their wrist watch: shows the message and 1-4 "
     "buttons with the captions you give (e.g. [\\\"Yes\\\",\\\"No\\\"] or [\\\"Yes\\\",\\\"No\\\","
     "\\\"Cancel\\\"]; write them in the user's language), vibrates, and waits until the user taps one. Returns the caption and index of the "
     "button pressed, or status timeout. Turkish letters are supported. Keep the message short (watch screen).\","
     "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"message\":{\"type\":\"string\",\"description\":\"question, "
     "a few short sentences\"},\"buttons\":{\"type\":\"array\",\"items\":{\"type\":\"string\"},\"minItems\":1,"
     "\"maxItems\":4,\"description\":\"button captions, short (1-2 words); the first one is highlighted\"},"
     "\"timeout_seconds\":{\"type\":\"integer\",\"description\":\"5-600, default 120\"}},\"required\":[\"message\","
     "\"buttons\"]}}",
     tool_ask_choice},
    {"ask_text", "Question + text answer",
     "{\"name\":\"ask_text\",\"description\":\"Ask the user on their wrist watch for a written answer: shows the "
     "message with an on-screen keyboard (Turkish letters), vibrates, and waits until the user sends the text. Returns "
     "the text (it may contain line breaks), or status timeout. Typing on a watch is slow: ask for short answers.\",\"inputSchema\":{"
     "\"type\":\"object\",\"properties\":{\"message\":{\"type\":\"string\"},\"placeholder\":{\"type\":\"string\","
     "\"description\":\"grey hint in the empty text box\"},\"timeout_seconds\":{\"type\":\"integer\",\"description\":"
     "\"5-600, default 300\"}},\"required\":[\"message\"]}}",
     tool_ask_text},
    {"live_listen_start", "Live listening",
     "{\"name\":\"live_listen_start\",\"description\":\"Switch the watch microphone on for live listening in a "
     "browser. Silent on purpose (field use, e.g. wildlife): no question on the watch, no sound, no vibration, the "
     "screen stays off. Returns the URL and PIN to open in a browser (press Listen there). Stops by itself after "
     "'minutes' (default 30, 0 = until live_listen_stop). The watch stays awake while listening: battery drains "
     "faster.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"minutes\":{\"type\":\"integer\","
     "\"description\":\"0-720, default 30; 0 = until stopped\"}}}}",
     tool_live_listen_start},
    {"live_listen_stop", NULL,  // no own row: follows "Live listening"
     "{\"name\":\"live_listen_stop\",\"description\":\"Switch the watch microphone off (ends live listening).\","
     "\"inputSchema\":{\"type\":\"object\",\"properties\":{}}}",
     tool_live_listen_stop},
    {"motion", "Motion sensor",
     "{\"name\":\"motion\",\"description\":\"Read the watch's accelerometer as plain numbers, averaged over "
     "window_ms (default 500). Axes are the watch screen's: right (screen's right edge), up (top edge), out (out of "
     "the screen). gravity_g: +1 g on an axis means that axis points straight up, away from the ground. tilt_deg.right "
     "/ .up: how far the right / top edge is above the horizontal (negative = below); tilt_deg.face: 0 = lying face up, "
     "90 = standing on an edge, 180 = face down. magnitude_g is about 1.0 when still; motion_g is the spread over the "
     "window (about 0 when still, larger when it moves). Silent: nothing shows on the watch.\",\"inputSchema\":{"
     "\"type\":\"object\",\"properties\":{\"window_ms\":{\"type\":\"integer\",\"description\":\"100-3000, "
     "default 500\"}}}}",
     tool_motion},
    {"battery", "Battery",
     "{\"name\":\"battery\",\"description\":\"The watch battery: percent (as on the watch face: from the voltage, "
     "changes slowly), percent_now (the estimate right now, corrected for the load), mV, usb (plugged in), "
     "charging, charge_mode (normal / limit_80 / off) and warned_below (the lowest threshold the watch has warned at, "
     "e.g. 20 or 10; 0 = no warning yet). Useful before a long task or live listening; the watch warns the user by "
     "itself below 20 % (Developer mode: any 10-90 %) and again at every further 10 % step.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{}}}",
     tool_battery},
    {"notify", "Notification",
     "{\"name\":\"notify\",\"description\":\"Tell the user something on their wrist watch without waiting for "
     "an answer (e.g. 'Build done, 3 tests failed' or 'Deploy finished'): the watch vibrates and chimes (unless quiet), "
     "shows the message until the user taps OK or 'seconds' pass, and this returns at once. For a decision use "
     "ask_choice instead. Keep it short (watch screen).\",\"inputSchema\":{\"type\":\"object\",\"properties\":{"
     "\"message\":{\"type\":\"string\"},\"seconds\":{\"type\":\"integer\",\"description\":\"3-300, "
     "default 15\"},\"quiet\":{\"type\":\"boolean\",\"description\":\"no sound, no vibration\"}},"
     "\"required\":[\"message\"]}}",
     tool_notify},
    {"screenshot", "Screenshot",
     "{\"name\":\"screenshot\",\"description\":\"See what the watch screen shows right now: returns a JPEG "
     "picture of the display (410x502, including any message or dialog on top). Silent on purpose: no sound, no "
     "flash, nothing saved on the watch. Works with the screen off too (it shows what would be drawn).\","
     "\"inputSchema\":{\"type\":\"object\",\"properties\":{}}}",
     tool_screenshot},
};
#define TOOL_N ((int)(sizeof(TOOLS) / sizeof(TOOLS[0])))

int mcp_tool_count(void) { return TOOL_N; }
const char *mcp_tool_name(int i) { return TOOLS[i].name; }
const char *mcp_tool_title(int i) { return TOOLS[i].title; }
// a tool without a title shares the switch of the tool before it (live_listen_stop
// goes with live_listen_start: one "Live listening" row on the watch)
static int switch_of(int i) { return (!TOOLS[i].title && i > 0) ? switch_of(i - 1) : i; }
bool mcp_tool_has_row(int i) { return TOOLS[i].title != NULL; }
bool mcp_tool_enabled(int i) { return (settings_get_i32("mcp_tools", -1) >> switch_of(i)) & 1; }
static bool tool_enabled_by_name(const char *name)
{
    for (int i = 0; i < TOOL_N; i++)
        if (!strcmp(TOOLS[i].name, name)) return mcp_tool_enabled(i);
    return false;
}
void mcp_tool_set_enabled(int i, bool on)
{
    int32_t m = settings_get_i32("mcp_tools", -1);
    m = on ? (m | (1 << i)) : (m & ~(1 << i));
    settings_set_i32("mcp_tools", m);
}

/* ---------- tool annotations (MCP 2025-06-18): a title and behaviour hints ---------- */

static const struct {
    const char *name, *title;
    bool read_only, idempotent;
} ANN[] = {
    {"ask_choice", "Ask on the watch (buttons)", true, false},
    {"ask_text", "Ask on the watch (written answer)", true, false},
    {"live_listen_start", "Start live listening", false, true},
    {"live_listen_stop", "Stop live listening", false, true},
    {"notify", "Notify on the watch", false, false},
    {"motion", "Motion sensor (accelerometer)", true, false},
    {"battery", "Battery", true, true},
    {"screenshot", "Screenshot of the watch", true, true},
};

static void annotate(cJSON *tool)
{
    const char *n = cJSON_GetStringValue(cJSON_GetObjectItem(tool, "name"));
    for (size_t i = 0; n && i < sizeof(ANN) / sizeof(ANN[0]); i++) {
        if (strcmp(n, ANN[i].name)) continue;
        cJSON_AddStringToObject(tool, "title", ANN[i].title);
        cJSON *a = cJSON_AddObjectToObject(tool, "annotations");
        cJSON_AddStringToObject(a, "title", ANN[i].title);
        cJSON_AddBoolToObject(a, "readOnlyHint", ANN[i].read_only);
        cJSON_AddBoolToObject(a, "destructiveHint", false);
        cJSON_AddBoolToObject(a, "idempotentHint", ANN[i].idempotent);
        cJSON_AddBoolToObject(a, "openWorldHint", false);
    }
}

/* ---------- resources: the watch's state, readable without calling a tool ---------- */

static const struct {
    const char *uri, *name, *title, *mime, *desc;
} RES[] = {
    {"watch://status", "status", "Watch status", "application/json",
     "Battery, Wi-Fi, Bluetooth, MCP, firmware version, uptime and local time."},
    {"watch://screen", "screen", "Watch screen", "image/jpeg", "What the display shows now (410x502 JPEG), taken silently."},
    {"watch://calls", "calls", "Recent MCP calls", "application/json", "The last tool calls the watch answered."},
    {"watch://claude-code", "claude-code", "Claude Code (terminal)", "application/json",
     "What Claude Code in the terminal is doing, from its hooks."},
    {"watch://battery-log", "battery-log", "Battery log", "application/json",
     "The battery once per wake-up and every 15 min while awake, the last 96 readings (oldest first): for "
     "measuring battery life, also across deep sleep with timed checks."},
    {"watch://crash", "crash", "Last crash", "application/json",
     "The last firmware crash, if any: task, panic reason, backtrace addresses, firmware and time. No memory "
     "contents, safe to share; decode the addresses with the firmware's .elf."},
};
#define RES_N ((int)(sizeof(RES) / sizeof(RES[0])))

static cJSON *resources_list(void)
{
    cJSON *r = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(r, "resources");
    for (int i = 0; i < RES_N; i++) {
        // the screen follows the Screenshot switch: switched off on the watch, it is not offered
        if (!strcmp(RES[i].uri, "watch://screen") && !tool_enabled_by_name("screenshot")) continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "uri", RES[i].uri);
        cJSON_AddStringToObject(o, "name", RES[i].name);
        cJSON_AddStringToObject(o, "title", RES[i].title);
        cJSON_AddStringToObject(o, "description", RES[i].desc);
        cJSON_AddStringToObject(o, "mimeType", RES[i].mime);
        cJSON_AddItemToArray(arr, o);
    }
    return r;
}

static cJSON *status_json(void)
{
    cJSON *o = cJSON_CreateObject();
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char ts[32];
    strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%S", &tm);
    cJSON_AddStringToObject(o, "local_time", ts);
    cJSON_AddStringToObject(o, "firmware", FW_VERSION);
    cJSON_AddNumberToObject(o, "uptime_s", (double)(esp_timer_get_time() / 1000000));
    static const char *const RR[] = {"unknown", "power_on", "external", "software", "panic", "int_watchdog",
                                      "task_watchdog", "watchdog", "deep_sleep", "brownout", "sdio", "usb", "jtag",
                                      "efuse", "power_glitch", "cpu_lockup"};
    int rr = esp_reset_reason();
    cJSON_AddStringToObject(o, "last_reset", rr >= 0 && rr < (int)(sizeof(RR) / sizeof(RR[0])) ? RR[rr] : "other");
    cJSON *mem = cJSON_AddObjectToObject(o, "memory");  // internal RAM is the scarce one (Wi-Fi, BT, SD, sound)
    cJSON_AddNumberToObject(mem, "internal_free", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(mem, "internal_largest", heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(mem, "internal_min", heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(mem, "dma_free", heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(mem, "psram_free", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    nvs_stats_t ns;
    if (nvs_get_stats(NULL, &ns) == ESP_OK) {  // settings flash: 32-byte entries
        cJSON_AddNumberToObject(mem, "nvs_used_entries", ns.used_entries);
        cJSON_AddNumberToObject(mem, "nvs_free_entries", ns.available_entries);
    }
    power_status_t p = {0};
    if (power_read(&p) == ESP_OK) {
        cJSON *b = cJSON_AddObjectToObject(o, "battery");
        cJSON_AddNumberToObject(b, "percent", p.percent);
        cJSON_AddNumberToObject(b, "mV", p.battery_mv);
        cJSON_AddBoolToObject(b, "usb", p.usb_present);
        cJSON_AddBoolToObject(b, "charging", p.charging);
    }
    wifi_mgr_status_t w;
    wifi_mgr_get_status(&w);
    cJSON *wi = cJSON_AddObjectToObject(o, "wifi");
    cJSON_AddBoolToObject(wi, "connected", w.state == WIFI_MGR_CONNECTED);
    cJSON_AddStringToObject(wi, "ip", w.ip);
    cJSON_AddNumberToObject(wi, "rssi", w.rssi);
    cJSON *bt = cJSON_AddObjectToObject(o, "bluetooth");
    cJSON_AddBoolToObject(bt, "on", ble_is_enabled());
    cJSON_AddBoolToObject(bt, "claude_desktop_linked", buddy_linked());
    cJSON_AddNumberToObject(o, "mcp_calls", mcp_call_count());
    return o;
}

static cJSON *text_contents(const char *uri, const char *mime, cJSON *json)
{
    char *s = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    cJSON *r = cJSON_CreateObject();
    cJSON *c = cJSON_AddArrayToObject(r, "contents");
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "uri", uri);
    cJSON_AddStringToObject(o, "mimeType", mime);
    cJSON_AddStringToObject(o, "text", s ? s : "{}");
    free(s);
    cJSON_AddItemToArray(c, o);
    return r;
}

// set by resource_read when a resource exists but could not be made right now (screen busy, no memory):
// the client then gets "try again" instead of "not found" (only the web server task runs this)
static bool s_res_busy;

static cJSON *resource_read(const char *uri)
{
    if (!strcmp(uri, "watch://status")) return text_contents(uri, "application/json", status_json());
    if (!strcmp(uri, "watch://calls")) {
        mcp_call_t c[12];
        int n = mcp_recent(c, 12);
        cJSON *a = cJSON_CreateArray();
        for (int i = 0; i < n; i++) {
            cJSON *o = cJSON_CreateObject();
            char ts[24];
            struct tm tm;
            localtime_r(&c[i].when, &tm);
            strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%S", &tm);
            cJSON_AddStringToObject(o, "time", ts);
            cJSON_AddStringToObject(o, "tool", c[i].tool);
            cJSON_AddBoolToObject(o, "ok", c[i].ok);
            cJSON_AddItemToArray(a, o);
        }
        return text_contents(uri, "application/json", a);
    }
    if (!strcmp(uri, "watch://claude-code")) {
        static EXT_RAM_BSS_ATTR cli_view_t v;  // ~700 bytes: not on the web server's stack
        cli_view(&v);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "state", !v.seen ? "unknown" : v.waiting ? "waiting" : v.working ? "working" : "idle");
        cJSON_AddStringToObject(o, "now", v.now);
        if (v.seen) cJSON_AddNumberToObject(o, "last_event_s", v.age_s);
        cJSON *e = cJSON_AddArrayToObject(o, "recent");
        for (int i = 0; i < v.n_entries; i++) cJSON_AddItemToArray(e, cJSON_CreateString(v.entries[i]));
        return text_contents(uri, "application/json", o);
    }
    if (!strcmp(uri, "watch://crash")) return text_contents(uri, "application/json", crash_report_json());
    if (!strcmp(uri, "watch://battery-log")) {
        static EXT_RAM_BSS_ATTR battery_log_rec_t r[BATTERY_LOG_N];  // web server task only
        int n = battery_log_read(r, BATTERY_LOG_N);
        cJSON *o = cJSON_CreateObject();
        cJSON *a = cJSON_AddArrayToObject(o, "records");
        for (int i = 0; i < n; i++) {
            cJSON *e = cJSON_CreateObject();
            char ts[24];
            time_t t = (time_t)r[i].t;
            struct tm tm;
            localtime_r(&t, &tm);
            strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%S", &tm);
            cJSON_AddStringToObject(e, "time", ts);
            cJSON_AddNumberToObject(e, "t", r[i].t);
            cJSON_AddNumberToObject(e, "percent", r[i].pct);
            cJSON_AddNumberToObject(e, "mV", r[i].mv);
            cJSON_AddBoolToObject(e, "usb", r[i].flags & BATTERY_LOG_USB);
            cJSON_AddBoolToObject(e, "charging", r[i].flags & BATTERY_LOG_CHARGING);
            cJSON_AddBoolToObject(e, "timed_wake", r[i].flags & BATTERY_LOG_TIMED);
            static const char *const WAKE[] = {"power_on", "gesture", "button", "timer"};
            static const char *const RST[] = {"deep_sleep", "power_on", "software", "panic", "watchdog", "brownout",
                                              "usb", "other"};
            cJSON_AddStringToObject(e, "wake", WAKE[BATTERY_LOG_WAKE(r[i].flags)]);  // records before 2026-12-09: 0s
            cJSON_AddStringToObject(e, "reset", RST[BATTERY_LOG_RESET(r[i].flags)]);
            cJSON_AddItemToArray(a, e);
        }
        return text_contents(uri, "application/json", o);
    }
    if (!strcmp(uri, "watch://screen")) {
        if (!tool_enabled_by_name("screenshot")) return NULL;  // Screenshot switched off on the watch
        uint8_t *jpg;
        size_t len;
        if (!screenshot_jpeg(&jpg, &len)) {
            s_res_busy = true;
            return NULL;
        }
        char *b64 = base64(jpg, len);
        free(jpg);
        if (!b64) {
            s_res_busy = true;
            return NULL;
        }
        cJSON *r = cJSON_CreateObject();
        cJSON *c = cJSON_AddArrayToObject(r, "contents");
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "uri", uri);
        cJSON_AddStringToObject(o, "mimeType", "image/jpeg");
        cJSON_AddStringToObject(o, "blob", b64);
        free(b64);
        cJSON_AddItemToArray(c, o);
        return r;
    }
    return NULL;
}

/* ---------- prompts: ready-made instructions (slash commands in Claude Code) ---------- */

static const struct {
    const char *name, *title, *desc, *text;
} PROMPTS[] = {
    {"away", "I am away from the computer",
     "Ask every question on the watch and report progress there.",
     "I am away from the computer and only have my watch. For every question or decision use the watch: ask_choice "
     "with short buttons (1-2 words) or ask_text for a short answer, with messages of at most three short lines. "
     "Before anything destructive or hard to undo, ask on the watch first. Use notify for progress at each milestone "
     "and a one-line summary when you are done."},
    {"notify_when_done", "Notify me when done",
     "Carry on as usual, then send a one-line summary to the watch.",
     "Work on the task as usual. When you are finished (or blocked), call notify on the watch with a one-line "
     "summary, e.g. 'Done: 42 tests passed, 3 failed' or 'Blocked: need the API key'."},
};
#define PROMPT_N ((int)(sizeof(PROMPTS) / sizeof(PROMPTS[0])))

static cJSON *prompts_list(void)
{
    cJSON *r = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(r, "prompts");
    for (int i = 0; i < PROMPT_N; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", PROMPTS[i].name);
        cJSON_AddStringToObject(o, "title", PROMPTS[i].title);
        cJSON_AddStringToObject(o, "description", PROMPTS[i].desc);
        cJSON_AddArrayToObject(o, "arguments");
        cJSON_AddItemToArray(arr, o);
    }
    return r;
}

static cJSON *prompt_get(const char *name)
{
    for (int i = 0; i < PROMPT_N; i++) {
        if (strcmp(name, PROMPTS[i].name)) continue;
        cJSON *r = cJSON_CreateObject();
        cJSON_AddStringToObject(r, "description", PROMPTS[i].desc);
        cJSON *msgs = cJSON_AddArrayToObject(r, "messages");
        cJSON *m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "role", "user");
        cJSON *c = cJSON_AddObjectToObject(m, "content");
        cJSON_AddStringToObject(c, "type", "text");
        cJSON_AddStringToObject(c, "text", PROMPTS[i].text);
        cJSON_AddItemToArray(msgs, m);
        return r;
    }
    return NULL;
}

/* ---------- JSON-RPC ---------- */

static esp_err_t send_json(httpd_req_t *req, cJSON *o)
{
    char *s = cJSON_PrintUnformatted(o);
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_sendstr(req, s);
    free(s);
    return e;
}

static cJSON *rpc_error(const cJSON *id, int code, const char *msg)
{
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "jsonrpc", "2.0");
    cJSON_AddItemToObject(r, "id", id ? cJSON_Duplicate(id, true) : cJSON_CreateNull());
    cJSON *e = cJSON_AddObjectToObject(r, "error");
    cJSON_AddNumberToObject(e, "code", code);
    cJSON_AddStringToObject(e, "message", msg);
    return r;
}

static cJSON *dispatch(const cJSON *req)
{
    const cJSON *id = cJSON_GetObjectItem(req, "id");
    const cJSON *method = cJSON_GetObjectItem(req, "method");
    const cJSON *params = cJSON_GetObjectItem(req, "params");
    if (!cJSON_IsString(method)) return rpc_error(id, -32600, "invalid request");
    const char *m = method->valuestring;
    if (!id) return NULL;  // notification (e.g. notifications/initialized): no answer

    cJSON *result = NULL;
    if (!strcmp(m, "initialize")) {
        // the client's version when the watch speaks it, otherwise the newest one it does
        static const char *const VERSIONS[] = {"2025-06-18", "2025-03-26", "2024-11-05"};
        const char *pv = cJSON_GetStringValue(cJSON_GetObjectItem(params, "protocolVersion"));
        const char *v = VERSIONS[0];
        for (size_t i = 0; pv && i < sizeof(VERSIONS) / sizeof(VERSIONS[0]); i++)
            if (!strcmp(pv, VERSIONS[i])) v = VERSIONS[i];
        result = cJSON_CreateObject();
        cJSON_AddStringToObject(result, "protocolVersion", v);
        cJSON *caps = cJSON_AddObjectToObject(result, "capabilities");
        cJSON_AddObjectToObject(caps, "tools");
        cJSON_AddObjectToObject(caps, "resources");
        cJSON_AddObjectToObject(caps, "prompts");
        cJSON *info = cJSON_AddObjectToObject(result, "serverInfo");
        cJSON_AddStringToObject(info, "name", "mcpwatch");
        cJSON_AddStringToObject(info, "title", "MCPWatch");
        cJSON_AddStringToObject(info, "version", FW_VERSION);
        cJSON_AddStringToObject(result, "instructions",
                                "The user's ESP32-S3 wrist watch. Use it to ask the user something when they are away "
                                "from the computer: ask_choice for a decision with buttons, ask_text for a short written "
                                "answer. Each call waits until they answer on the watch (or times out). "
                                "live_listen_start / live_listen_stop switch the watch microphone on/off for live "
                                "listening in a browser, silently. screenshot returns a picture of the watch screen, "
                                "silently. notify tells the user something without waiting for an answer. motion reads "
                                "the accelerometer (numbers in the screen's axes). battery reads the battery (percent "
                                "as on the face, voltage, USB, charging). A tool the user switched off on the watch "
                                "is not listed. Resources: watch://status, watch://screen (only while screenshot is "
                                "on), watch://calls, watch://claude-code, watch://battery-log, watch://crash.");
    } else if (!strcmp(m, "ping")) {
        result = cJSON_CreateObject();
    } else if (!strcmp(m, "tools/list")) {
        result = cJSON_CreateObject();
        cJSON *arr = cJSON_AddArrayToObject(result, "tools");
        for (int i = 0; i < TOOL_N; i++) {
            if (!mcp_tool_enabled(i)) continue;
            cJSON *t = cJSON_Parse(TOOLS[i].schema);
            annotate(t);
            cJSON_AddItemToArray(arr, t);
        }
    } else if (!strcmp(m, "resources/list")) {
        result = resources_list();
    } else if (!strcmp(m, "resources/templates/list")) {
        result = cJSON_CreateObject();
        cJSON_AddArrayToObject(result, "resourceTemplates");
    } else if (!strcmp(m, "resources/read")) {
        const char *uri = cJSON_GetStringValue(cJSON_GetObjectItem(params, "uri"));
        s_res_busy = false;
        result = uri ? resource_read(uri) : NULL;
        if (!result && s_res_busy) return rpc_error(id, -32603, "the screen was busy or out of memory - try again");
        if (!result) return rpc_error(id, -32002, "resource not found");
    } else if (!strcmp(m, "prompts/list")) {
        result = prompts_list();
    } else if (!strcmp(m, "prompts/get")) {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(params, "name"));
        result = name ? prompt_get(name) : NULL;
        if (!result) return rpc_error(id, -32602, "unknown prompt");
    } else if (!strcmp(m, "tools/call")) {
        const cJSON *name = cJSON_GetObjectItem(params, "name");
        const cJSON *args = cJSON_GetObjectItem(params, "arguments");
        const char *n = cJSON_IsString(name) ? name->valuestring : "";
        int i = 0;
        while (i < TOOL_N && strcmp(n, TOOLS[i].name)) i++;
        if (i == TOOL_N) {
            log_call(n, false);
            return rpc_error(id, -32602, "unknown tool");
        }
        if (!mcp_tool_enabled(i)) {
            log_call(n, false);
            return rpc_error(id, -32602, "tool switched off on the watch");
        }
        ESP_LOGI(TAG, "tool %s", n);
        result = TOOLS[i].fn(args);
        log_call(n, result != NULL);
        if (!result) return rpc_error(id, -32602, "invalid arguments");
    } else {
        return rpc_error(id, -32601, "method not found");
    }
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "jsonrpc", "2.0");
    cJSON_AddItemToObject(r, "id", cJSON_Duplicate(id, true));
    cJSON_AddItemToObject(r, "result", result);
    return r;
}

/* ---------- who may call (2026-12-11, a review) ----------
 * The Mac scripts sign their requests like the watch signs its requests to the queue, so the token never
 * crosses the network: Authorization: MCPW-HMAC <unix time> <hex HMAC(token, "<time>\n<METHOD>\n<path>\n<body>")>.
 * Accepted within AUTH_WINDOW_S of the watch's clock and once: every signature accepted in the last 2 windows is
 * kept (its first 64 bits) and refused again; when AUTH_SEEN are that fresh, new requests are refused until the oldest
 * is old enough (fail closed, logged) - until 2026-12-13 a ring of 64 let a request be replayed after 64 others.
 * When the clocks differ, the 401 says the watch's time ({"error":"clock","time":N}), signed for that request
 * like a queue answer (X-MCPWatch-Sig), and the Mac signs again with it. "Bearer <token>" still works (the README's
 * direct HTTP set-up). The web server handles one request at a time, so the state below needs no lock. */
#define AUTH_WINDOW_S 120
#define AUTH_SEEN     1024  // ~4 requests a second for 4 minutes; 12 KB in PSRAM
static char s_auth[112];  // this request's Authorization header
static EXT_RAM_BSS_ATTR uint64_t s_seen_sig[AUTH_SEEN];  // the signature's first 16 hex digits
static EXT_RAM_BSS_ATTR uint32_t s_seen_at[AUTH_SEEN];   // seconds since start + 1; 0 = free
static int s_seen_next;  // the oldest entry (the list is filled in time order)

static int8_t s_direct = -1;  // Direct HTTP: -1 = not read from NVS yet (read once, not on every request)

bool mcp_direct_http(void)
{
    if (s_direct < 0) s_direct = settings_get_i32("mcp_direct", 0) ? 1 : 0;
    return s_direct;
}

void mcp_set_direct_http(bool on)
{
    s_direct = on;
    settings_set_i32("mcp_direct", on);
}

mcp_auth_t mcp_auth_start(httpd_req_t *req)
{
    if (httpd_req_get_hdr_value_str(req, "Authorization", s_auth, sizeof(s_auth)) != ESP_OK) return MCP_AUTH_NO;
    if (!strncmp(s_auth, "MCPW-HMAC ", 10)) return MCP_AUTH_SIGNED;
    if (strncmp(s_auth, "Bearer ", 7)) return MCP_AUTH_NO;
    const char *tok = mcp_token(), *got = s_auth + 7;
    size_t n = strlen(tok);
    if (strlen(got) != n) return MCP_AUTH_NO;
    uint8_t diff = 0;  // constant time
    for (size_t i = 0; i < n; i++) diff |= (uint8_t)(tok[i] ^ got[i]);
    if (diff) return MCP_AUTH_NO;
    if (!mcp_direct_http()) {
        ESP_LOGW(TAG, "%s: the token itself was sent, but Direct HTTP is off (MCP > Connection)", req->uri);
        return MCP_AUTH_DIRECT_OFF;
    }
    return MCP_AUTH_BEARER;
}

mcp_auth_t mcp_auth_body(httpd_req_t *req, const char *body)
{
    long long ts = 0;
    if (!mcpw_request_ok(mcp_token(), s_auth, "POST", req->uri, body ? body : "", &ts)) return MCP_AUTH_NO;
    long long now = (long long)time(NULL);
    if (ts < now - AUTH_WINDOW_S || ts > now + AUTH_WINDOW_S) return MCP_AUTH_CLOCK;
    char head[17];
    strlcpy(head, strrchr(s_auth, ' ') + 1, sizeof(head));  // checked as 64 hex digits by mcpw_request_ok
    uint64_t sig = strtoull(head, NULL, 16);
    uint32_t t = (uint32_t)(esp_timer_get_time() / 1000000) + 1;
    for (int i = 0; i < AUTH_SEEN; i++)
        if (s_seen_at[i] && t - s_seen_at[i] < 2 * AUTH_WINDOW_S && s_seen_sig[i] == sig) {
            ESP_LOGW(TAG, "%s: a signature seen before - refused", req->uri);
            return MCP_AUTH_NO;
        }
    if (s_seen_at[s_seen_next] && t - s_seen_at[s_seen_next] < 2 * AUTH_WINDOW_S) {
        ESP_LOGW(TAG, "%s: %d signed requests in %d s - refused until the oldest is %d s old", req->uri, AUTH_SEEN,
                 2 * AUTH_WINDOW_S, 2 * AUTH_WINDOW_S);
        return MCP_AUTH_BUSY;
    }
    s_seen_sig[s_seen_next] = sig;
    s_seen_at[s_seen_next] = t;
    s_seen_next = (s_seen_next + 1) % AUTH_SEEN;
    return MCP_AUTH_OK;
}

esp_err_t mcp_auth_refuse(httpd_req_t *req, mcp_auth_t why)
{
    if (why == MCP_AUTH_BUSY) {  // not a wrong token: the computer must not start pairing again
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "too many signed requests: try again in a minute");
    }
    httpd_resp_set_status(req, "401 Unauthorized");
    if (why == MCP_AUTH_DIRECT_OFF)  // the right token, the wrong way: say how to allow it
        return httpd_resp_sendstr(req, "Direct HTTP is off on the watch (MCP > Connection > Direct HTTP)");
    if (why != MCP_AUTH_CLOCK) return httpd_resp_sendstr(req, "token required");
    static char body[64], sig[65];  // the header must live until the answer is sent
    snprintf(body, sizeof(body), "{\"error\":\"clock\",\"time\":%lld}", (long long)time(NULL));
    if (mcpw_answer_sig(mcp_token(), s_auth, 401, body, sig)) httpd_resp_set_hdr(req, "X-MCPWatch-Sig", sig);
    ESP_LOGW(TAG, "%s: the Mac's clock differs from the watch's - told it our time", req->uri);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

esp_err_t mcp_handle(httpd_req_t *req)
{
    mcp_auth_t auth = mcp_auth_start(req);
    if (auth == MCP_AUTH_NO || auth == MCP_AUTH_DIRECT_OFF) return mcp_auth_refuse(req, auth);
    char origin[8];
    if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) != ESP_ERR_NOT_FOUND) {
        // a web page in a browser (DNS rebinding): MCP clients send no Origin (spec: validate it)
        httpd_resp_set_status(req, "403 Forbidden");
        return httpd_resp_sendstr(req, "browser requests are not accepted");
    }
    if (!s_enabled) {  // the web server may be up for Files / Walkie only
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "MCP is switched off on the watch");
    }
    if (req->method != HTTP_POST) {  // no server-initiated stream (SSE)
        httpd_resp_set_status(req, "405 Method Not Allowed");
        return httpd_resp_sendstr(req, "");
    }
    if (req->content_len <= 0 || req->content_len > 8192) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "");
    }
    char *body = heap_caps_malloc(req->content_len + 1, MALLOC_CAP_SPIRAM);
    if (!body) return ESP_ERR_NO_MEM;
    int got = 0;
    while (got < (int)req->content_len) {
        int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r <= 0) { free(body); return ESP_FAIL; }
        got += r;
    }
    body[got] = 0;
    if (auth == MCP_AUTH_SIGNED && (auth = mcp_auth_body(req, body)) != MCP_AUTH_OK) {
        free(body);
        return mcp_auth_refuse(req, auth);
    }
    cJSON *in = cJSON_Parse(body);
    free(body);
    if (!in) {
        cJSON *e = rpc_error(NULL, -32700, "parse error");
        esp_err_t r = send_json(req, e);
        cJSON_Delete(e);
        return r;
    }

    // what this request is, for the slow-request log below
    char what[64] = "batch";
    if (!cJSON_IsArray(in)) {
        const cJSON *m = cJSON_GetObjectItem(in, "method"), *p = cJSON_GetObjectItem(in, "params");
        const cJSON *n = cJSON_IsObject(p) ? cJSON_GetObjectItem(p, "name") : NULL;
        const cJSON *u = cJSON_IsObject(p) ? cJSON_GetObjectItem(p, "uri") : NULL;
        snprintf(what, sizeof(what), "%s %s", cJSON_IsString(m) ? m->valuestring : "?",
                 cJSON_IsString(n) ? n->valuestring : cJSON_IsString(u) ? u->valuestring : "");
    }
    int64_t t0 = esp_timer_get_time();
    cJSON *out;
    if (cJSON_IsArray(in)) {  // batch
        out = cJSON_CreateArray();
        const cJSON *it;
        cJSON_ArrayForEach(it, in) {
            cJSON *r = dispatch(it);
            if (r) cJSON_AddItemToArray(out, r);
        }
    } else {
        out = dispatch(in);
    }
    int64_t ms = (esp_timer_get_time() - t0) / 1000;
    if (ms > 3000) ESP_LOGW(TAG, "slow request: %s took %lld ms", what, (long long)ms);  // ask_* wait for you: expected
    cJSON_Delete(in);
    if (!out || (cJSON_IsArray(out) && !cJSON_GetArraySize(out))) {
        if (out) cJSON_Delete(out);
        httpd_resp_set_status(req, "202 Accepted");  // only notifications
        return httpd_resp_send(req, NULL, 0);
    }
    // a caller that sent X-MCPWatch-Nonce gets the answer signed (2026-12-10, a review for Codex: its
    // permission questions come through here): X-MCPWatch-Sig = HMAC(token, "hook\n<nonce>\nmcp\n<body>")
    // (mcpw_hook_sig with the reason "mcp", which no permission reply uses). Without a nonce: as before.
    char nonce[33];
    if (httpd_req_get_hdr_value_str(req, "X-MCPWatch-Nonce", nonce, sizeof(nonce)) != ESP_OK || !mcpw_nonce_ok(nonce))
        nonce[0] = 0;
    char *s = cJSON_PrintUnformatted(out);
    cJSON_Delete(out);
    if (!s) return ESP_ERR_NO_MEM;
    static char sig[65];  // the header must live until the answer is sent
    if (nonce[0] && mcpw_hook_sig(mcp_token(), nonce, "mcp", s, sig)) httpd_resp_set_hdr(req, "X-MCPWatch-Sig", sig);
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_sendstr(req, s);
    free(s);
    return e;
}

/* ---------- Claude Code PermissionRequest hook ----------
 * Hook on the Mac: mac/watch_permission.sh -> watch_queue.py permission, which posts Claude Code's request
 * JSON here (Bearer token) and prints the answer below as the hook's output; the hook's timeout is 86400 s.
 * An empty object = no decision: the terminal prompt decides; X-MCPWatch-Reason "timeout" (no answer on
 * the watch within HOOK_ASK_S) makes the Mac pass the question on to the queue. */

#define HOOK_ASK_S 150

static const char *base_name(const char *p)
{
    const char *b = strrchr(p, '/');
    return b && b[1] ? b + 1 : p;
}

static const char *str_of(const cJSON *o, const char *k)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

// The whole request, not cut here: the card keeps a long one to its first and last ~0.5 KB (UI_ASK_MSG_MAX,
// 2026-12-10). The file's full path (was only its name), and for other tools their input as JSON.
// Freed by the caller; NULL without memory.
static char *hook_message(const cJSON *in)
{
    const char *tool = str_of(in, "tool_name");
    const cJSON *ti = cJSON_GetObjectItem(in, "tool_input");
    const char *cwd = str_of(in, "cwd");
    const char *a = "", *b = "";
    char *json = NULL;
    if (!tool) tool = "?";
    const char *what;
    if (!strcmp(tool, "Bash")) {
        what = "Run this command?";
        if (str_of(ti, "command")) a = str_of(ti, "command");
        if (str_of(ti, "description")) b = str_of(ti, "description");
    } else if (!strcmp(tool, "Edit") || !strcmp(tool, "MultiEdit") || !strcmp(tool, "Write") ||
               !strcmp(tool, "NotebookEdit")) {
        what = !strcmp(tool, "Write") ? "Write this file?" : "Edit this file?";
        const char *f = str_of(ti, "file_path") ? str_of(ti, "file_path") : str_of(ti, "notebook_path");
        if (f) a = f;
    } else if (!strcmp(tool, "WebFetch")) {
        what = "Open this web page?";
        if (str_of(ti, "url")) a = str_of(ti, "url");
    } else if (!strcmp(tool, "WebSearch")) {
        what = "Search the web?";
        if (str_of(ti, "query")) a = str_of(ti, "query");
    } else {
        what = "Use this tool?";
        a = tool;
        if (cJSON_IsObject(ti) && cJSON_GetArraySize(ti) > 0) json = cJSON_PrintUnformatted(ti);
        if (json) b = json;
    }
    char *msg = NULL;
    if (asprintf(&msg, "%s%s%s\n\n%s%s%s", cwd ? base_name(cwd) : "", cwd ? "\n" : "", what, a, b[0] ? "\n\n" : "",
                 b) < 0)
        msg = NULL;
    if (json) cJSON_free(json);
    return msg;
}

// reason for "no decision" (header X-MCPWatch-Reason): "timeout" lets the Mac hook pass
// the question on to the queue; "terminal" / "buddy" leave it to the terminal / Desktop
// The reply is signed (2026-12-10, a review): X-MCPWatch-Sig = HMAC(token, "hook\n<the Mac's
// nonce>\n<reason>\n<body>") (mcpw_sign.h), so the Mac acts only on a reply this watch made for this request.
static char s_hook_nonce[33];  // the request's X-MCPWatch-Nonce (one hook at a time: single-request server)

static esp_err_t hook_reply_why(httpd_req_t *req, const char *behavior, const char *message, const char *why)
{
    if (why) httpd_resp_set_hdr(req, "X-MCPWatch-Reason", why);
    cJSON *o = cJSON_CreateObject();
    if (behavior) {
        cJSON *h = cJSON_AddObjectToObject(o, "hookSpecificOutput");
        cJSON_AddStringToObject(h, "hookEventName", "PermissionRequest");
        cJSON *d = cJSON_AddObjectToObject(h, "decision");
        cJSON_AddStringToObject(d, "behavior", behavior);
        if (message) cJSON_AddStringToObject(d, "message", message);
    }
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (!s) return ESP_ERR_NO_MEM;
    static char sig[65];  // the header must live until the reply is sent
    if (!mcpw_hook_sig(mcp_token(), s_hook_nonce, why, s, sig)) {
        free(s);
        httpd_resp_set_status(req, "400 Bad Request");  // no nonce from the Mac: nothing it could check
        return httpd_resp_sendstr(req, "X-MCPWatch-Nonce required");
    }
    httpd_resp_set_hdr(req, "X-MCPWatch-Sig", sig);
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_sendstr(req, s);
    free(s);
    return e;
}

static esp_err_t hook_reply(httpd_req_t *req, const char *behavior, const char *message)
{
    return hook_reply_why(req, behavior, message, NULL);
}

/* ---------- pairing: the token to a computer, only with Allow on the watch (2026-12-05) ----------
 * POST /pair {"name": "<computer name>", "code": "<6 digits>"}, no token (that is what it hands out).
 * The watch asks "Pair this computer?" with the name, the computer's address and the code it shows in its
 * terminal or a notification; Allow -> 200 {"token": "...", "ip": "..."}, Deny / no answer (60 s) -> 403 and no new
 * pairing question for 60 s, then 10 min, then 1 h when it happens again in a row (see PAIR_QUIET_US).
 * Browsers (Origin header) are refused. The token goes
 * over plain HTTP like every MCP request does (README, Security). */
#define PAIR_ASK_S      60
// quiet after a Deny or no answer, longer each time in a row: 60 s, 10 min, 1 h (an Allow or a restart resets it),
// so a device on the network cannot keep putting "Pair this computer?" on the screen
static const int64_t PAIR_QUIET_US[] = {60 * 1000000LL, 10 * 60 * 1000000LL, 60 * 60 * 1000000LL};
static int64_t s_pair_quiet_until;
static int s_pair_refused;  // Deny / no answer in a row

static esp_err_t pair_reply(httpd_req_t *req, const char *status, const char *json)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json);
}

esp_err_t mcp_pair_handle(httpd_req_t *req)
{
    char origin[8];
    if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) != ESP_ERR_NOT_FOUND)
        return pair_reply(req, "403 Forbidden", "{\"error\":\"browser requests are not accepted\"}");
    if (!s_enabled) return pair_reply(req, "503 Service Unavailable", "{\"error\":\"MCP is switched off on the watch\"}");
    if (esp_timer_get_time() < s_pair_quiet_until)
        return pair_reply(req, "429 Too Many Requests",
                          "{\"error\":\"pairing was refused on the watch - try again later, or press Allow when asked\"}");
    if (req->content_len <= 0 || req->content_len > 512)
        return pair_reply(req, "400 Bad Request", "{\"error\":\"bad request\"}");
    char body[513];
    int got = 0;
    while (got < (int)req->content_len) {
        int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r <= 0) return ESP_FAIL;
        got += r;
    }
    body[got] = 0;
    cJSON *in = cJSON_Parse(body);
    const char *name = in ? str_of(in, "name") : NULL, *code = in ? str_of(in, "code") : NULL;
    bool code_ok = code && strlen(code) == 6;
    for (int i = 0; code_ok && i < 6; i++) code_ok = code[i] >= '0' && code[i] <= '9';
    if (!name || !*name || !code_ok) {
        cJSON_Delete(in);
        return pair_reply(req, "400 Bad Request", "{\"error\":\"name and a 6-digit code are needed\"}");
    }
    char nm[40];
    utf8_cut(nm, sizeof(nm), name);
    for (char *p = nm; *p; p++)
        if ((unsigned char)*p < 32) *p = ' ';  // one line on the watch
    char cd[8];
    strlcpy(cd, code, sizeof(cd));
    cJSON_Delete(in);

    char ip[48] = "?";
    struct sockaddr_in6 a;
    socklen_t al = sizeof(a);
    if (getpeername(httpd_req_to_sockfd(req), (struct sockaddr *)&a, &al) == 0) {
        uint32_t v4 = a.sin6_family == AF_INET ? ((struct sockaddr_in *)&a)->sin_addr.s_addr : a.sin6_addr.un.u32_addr[3];
        inet_ntop(AF_INET, &v4, ip, sizeof(ip));
    }
    char msg[256];
    snprintf(msg, sizeof(msg), "Pair this computer?\n%s\n%s\n\nCode %s - allow only if your computer shows the same code "
             "(terminal or notification). It gets the MCP token. Not expecting this? Deny.", nm, ip, cd);
    // Deny first: the first button is the highlighted one, and an unexpected question should not be one tap from Allow
    static const char *const btns[] = {"Deny", "Allow"};
    int idx = -1;
    ui_ask_result_t r = ui_ask_choice(false, msg, btns, 2, PAIR_ASK_S, &idx);
    if (r == UI_ASK_BUSY) return pair_reply(req, "409 Conflict", "{\"error\":\"another question is on the watch\"}");
    if (r != UI_ASK_OK || idx != 1) {
        int n = sizeof(PAIR_QUIET_US) / sizeof(PAIR_QUIET_US[0]);
        s_pair_quiet_until = esp_timer_get_time() + PAIR_QUIET_US[s_pair_refused < n ? s_pair_refused : n - 1];
        if (s_pair_refused < n) s_pair_refused++;
        ESP_LOGW(TAG, "pairing with %s (%s) %s", nm, ip, r == UI_ASK_OK ? "denied" : "not answered");
        return pair_reply(req, "403 Forbidden", r == UI_ASK_OK ? "{\"error\":\"denied on the watch\"}"
                                                               : "{\"error\":\"not answered on the watch\"}");
    }
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "token", mcp_token());
    cJSON_AddStringToObject(o, "ip", st.ip);
    char *out = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    s_pair_refused = 0;
    ESP_LOGI(TAG, "paired with %s (%s)", nm, ip);
    log_call("pair", true);
    esp_err_t e = pair_reply(req, "200 OK", out ? out : "{}");
    free(out);
    return e;
}

// While a permission question waits on the watch, the Mac's hook keeps the connection
// open. Claude Code also asks in the terminal; answered there, it ends the hook and the
// connection closes: this task notices (peek returns 0) and closes the question.
static volatile int s_hook_fd = -1;
static psram_task_t s_hook_watch_t;  // stack in PSRAM, reused (psram_task.c)
static volatile bool s_hook_watch;    // the watcher runs
static void hook_watch_task(void *arg)
{
    (void)arg;
    while (s_hook_fd >= 0) {
        vTaskDelay(pdMS_TO_TICKS(500));
        int fd = s_hook_fd;
        if (fd < 0) break;
        char c;
        int n = recv(fd, &c, 1, MSG_PEEK | MSG_DONTWAIT);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
            ESP_LOGI(TAG, "permission: the hook closed the connection (answered in the terminal)");
            ui_ask_dismiss();
            break;
        }
    }
    s_hook_watch = false;
    psram_task_end();
}

bool mcp_hook_covered_by_buddy(httpd_req_t *req)
{
    char ep[24];
    if (httpd_req_get_hdr_value_str(req, "X-Claude-Entrypoint", ep, sizeof(ep)) != ESP_OK) return false;
    return !strcmp(ep, "claude-desktop") && buddy_linked();
}

static void drain_body(httpd_req_t *req)
{
    char buf[256];
    int left = req->content_len;
    while (left > 0) {
        int r = httpd_req_recv(req, buf, left < (int)sizeof(buf) ? left : (int)sizeof(buf));
        if (r <= 0) break;
        left -= r;
    }
}

esp_err_t mcp_hook_handle(httpd_req_t *req)
{
    mcp_auth_t auth = mcp_auth_start(req);
    if (auth == MCP_AUTH_NO || auth == MCP_AUTH_DIRECT_OFF) return mcp_auth_refuse(req, auth);
    if (!s_enabled) {
        httpd_resp_set_status(req, "503 Service Unavailable");  // curl -f fails: terminal prompt
        return httpd_resp_sendstr(req, "MCP is switched off on the watch");
    }
    if (httpd_req_get_hdr_value_str(req, "X-MCPWatch-Nonce", s_hook_nonce, sizeof(s_hook_nonce)) != ESP_OK ||
        !mcpw_nonce_ok(s_hook_nonce)) {
        // a Mac script from before 2026-12-10 (it would not check the signature): it goes to the queue
        s_hook_nonce[0] = 0;
        drain_body(req);
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "X-MCPWatch-Nonce required");
    }
    if (req->content_len <= 0 || req->content_len > 512 * 1024) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "");
    }
    char *body = heap_caps_malloc(req->content_len + 1, MALLOC_CAP_SPIRAM);
    if (!body) return ESP_ERR_NO_MEM;
    int got = 0;
    while (got < (int)req->content_len) {
        int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r <= 0) { free(body); return ESP_FAIL; }
        got += r;
    }
    body[got] = 0;
    // checked before any signed reply below: an unchecked request must not get one
    if (auth == MCP_AUTH_SIGNED && (auth = mcp_auth_body(req, body)) != MCP_AUTH_OK) {
        free(body);
        return mcp_auth_refuse(req, auth);
    }
    cJSON *in = cJSON_Parse(body);
    free(body);
    if (!in) return hook_reply(req, NULL, NULL);
    // Claude Desktop asks over Bluetooth instead - if it sends this tool's prompt there (buddy_sends_prompts: on
    // Windows its file tools' prompts do not come)
    const char *ltool = str_of(in, "tool_name");
    bool desktop_bt = mcp_hook_covered_by_buddy(req);  // Claude Desktop, linked over Bluetooth
    uint32_t from_ip = 0;  // which computer: the linked Desktop or another one (buddy_sends_prompts)
    {
        struct sockaddr_in6 a;
        socklen_t al = sizeof(a);
        if (getpeername(httpd_req_to_sockfd(req), (struct sockaddr *)&a, &al) == 0)
            from_ip = a.sin6_family == AF_INET ? ((struct sockaddr_in *)&a)->sin_addr.s_addr : a.sin6_addr.un.u32_addr[3];
    }
    if (desktop_bt && buddy_sends_prompts(ltool, from_ip)) {
        ESP_LOGI(TAG, "permission hook from Claude Desktop (%s): left to Hardware Buddy", ltool ? ltool : "?");
        buddy_left_hook(ltool, from_ip);
        cJSON_Delete(in);
        return hook_reply_why(req, NULL, NULL, "buddy");
    }
    char *msg = hook_message(in);
    if (!msg) {
        cJSON_Delete(in);
        return ESP_ERR_NO_MEM;
    }
    const char *tool = str_of(in, "tool_name");
    char toolname[24];
    snprintf(toolname, sizeof(toolname), "hook:%s", tool ? tool : "?");
    char tool_copy[32];
    strlcpy(tool_copy, tool ? tool : "", sizeof(tool_copy));
    cJSON_Delete(in);

    static const char *const btns[] = {"Allow", "Deny", "Ask in terminal"};
    int idx = -1;
    s_hook_fd = httpd_req_to_sockfd(req);
    s_hook_watch = true;
    if (psram_task_start(&s_hook_watch_t, hook_watch_task, "hook_watch", 3072, 3, NULL) != ESP_OK) s_hook_watch = false;
    // a Bluetooth prompt for the same tool from that Desktop now is the same question (not a terminal's)
    if (desktop_bt) buddy_hook_card(tool_copy, true);
    ui_ask_result_t r = ui_ask_choice(false, msg, btns, 3, HOOK_ASK_S, &idx);
    if (desktop_bt) buddy_hook_card(tool_copy, false);
    free(msg);
    s_hook_fd = -1;
    for (int i = 0; i < 20 && s_hook_watch; i++) vTaskDelay(pdMS_TO_TICKS(50));  // let the watcher end
    log_call(toolname, r == UI_ASK_OK);
    ESP_LOGI(TAG, "permission %s -> %s", toolname,
             r == UI_ASK_OK ? btns[idx] : r == UI_ASK_CANCELLED ? "withdrawn / closed" : "no answer");
    if (r == UI_ASK_TIMEOUT) return hook_reply_why(req, NULL, NULL, "timeout");  // the Mac passes it to the queue
    if (r != UI_ASK_OK || idx == 2) return hook_reply_why(req, NULL, NULL, "terminal");  // terminal decides
    if (idx == 0) return hook_reply(req, "allow", NULL);
    return hook_reply(req, "deny", "The user denied this on the watch.");
}
