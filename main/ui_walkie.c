// Walkie app: the watch microphone live in a browser at http://<ip>/walkie.
// On/off switch; leaving while it is on asks STOP / BACKGROUND / CANCEL.
// In the background the mic keeps streaming, the watch stays awake (screen dark).
#include "ui_walkie.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "file_server.h"
#include "glass_theme.h"
#include "settings.h"
#include "ui_common.h"
#include "walkie.h"
#include "wifi_mgr.h"

static lv_obj_t *s_scr, *s_sw, *s_url, *s_pin, *s_state, *s_bar, *s_hint, *s_wifi_btn;
static lv_obj_t *s_ask;          // leave dialog
static bool s_on;                // the user wants the walkie on
static bool s_bg;                // running in the background (left the screen with BACKGROUND)
static bool s_held;              // our reference on the web server
// MCP live_listen_start / _stop: asked from the web server's task, carried out here in
// the UI loop. Silent on purpose (field use, e.g. listening to wildlife): no question,
// no sound, no vibration, the screen stays as it is.
static volatile int s_remote_req;      // 0 none, 1 start, 2 stop
static volatile int s_remote_min;      // minutes, 0 = until stopped
static int64_t s_remote_until;         // esp_timer us; 0 = no time limit

static void on_wifi(lv_event_t *e) { (void)e; ui_go_wifi_page(); }

static void stop_all(void)
{
    walkie_stop();
    if (s_held) {
        file_server_stop();
        s_held = false;
    }
}

static void set_on(bool on)
{
    s_on = on;
    if (on) {
        if (!settings_get_wifi()) {  // the walkie needs Wi-Fi: Settings shows it on too
            settings_set_wifi(true);
            wifi_mgr_set_enabled(true);
        }
    } else {
        s_bg = false;
        stop_all();
    }
    if (on) lv_obj_add_state(s_sw, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_sw, LV_STATE_CHECKED);
}

static void on_switch(lv_event_t *e) { set_on(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED)); }

/* ---------- leave: STOP / BACKGROUND / CANCEL ---------- */

static void on_stop(lv_event_t *e)
{
    (void)e;
    set_on(false);
    ui_go_desktop();
}

static void on_background(lv_event_t *e)
{
    (void)e;
    s_bg = true;
    ui_go_desktop();
}

static void on_cancel(lv_event_t *e)
{
    (void)e;
    go(s_scr, false);
}

static void leave(lv_event_t *e)
{
    (void)e;
    if (!s_on) {
        stop_all();
        ui_go_desktop();
        return;
    }
    go(s_ask, true);
}

static void build_ask(void)
{
    s_ask = new_screen();
    lv_obj_remove_flag(s_ask, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *ic = lv_label_create(s_ask);
    lv_obj_set_style_text_font(ic, glass_font(48), 0);
    lv_obj_set_style_text_color(ic, lv_color_hex(C_WARN), 0);
    lv_label_set_text(ic, LV_SYMBOL_AUDIO);
    lv_obj_align(ic, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_t *t = lv_label_create(s_ask);
    lv_obj_set_width(t, 330);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(t, glass_font(20), 0);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(t, "Stop the walkie?\n\nSTOP: the microphone goes off.\n"
                         "BACKGROUND: keeps streaming, the watch stays awake (screen dark).");
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 104);
    // stacked, clear of the rounded bottom corners
    lv_obj_t *b1 = pill_button(s_ask, "STOP", 280, 54);
    lv_obj_set_style_bg_color(b1, lv_color_hex(C_BAD), 0);
    lv_obj_align(b1, LV_ALIGN_BOTTOM_MID, 0, -176);
    lv_obj_add_event_cb(b1, on_stop, LV_EVENT_CLICKED, NULL);
    lv_obj_t *b2 = pill_button(s_ask, "BACKGROUND", 280, 54);
    lv_obj_set_style_bg_color(b2, lv_color_hex(C_ACCENT), 0);
    lv_obj_align(b2, LV_ALIGN_BOTTOM_MID, 0, -114);
    lv_obj_add_event_cb(b2, on_background, LV_EVENT_CLICKED, NULL);
    lv_obj_t *b3 = pill_button(s_ask, "CANCEL", 280, 54);
    lv_obj_align(b3, LV_ALIGN_BOTTOM_MID, 0, -52);
    lv_obj_add_event_cb(b3, on_cancel, LV_EVENT_CLICKED, NULL);
}

/* ---------- running ---------- */

// start / stop the server and the mic to match the switch and Wi-Fi
static bool run(void)
{
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    if (!s_on || st.state != WIFI_MGR_CONNECTED) {
        stop_all();
        return false;
    }
    if (!s_held) s_held = file_server_start();
    if (s_held && !walkie_is_active()) walkie_start();
    return s_held && walkie_is_active();
}

static void refresh(void)
{
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    bool live = run();
    bool connected = st.state == WIFI_MGR_CONNECTED;
    if (connected) lv_obj_add_flag(s_wifi_btn, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(s_wifi_btn, LV_OBJ_FLAG_HIDDEN);

    if (!s_on) {
        lv_label_set_text(s_url, "Walkie is off");
        lv_label_set_text(s_pin, "");
        lv_label_set_text(s_hint, "Switch it on to hear the watch microphone in a browser.");
        lv_label_set_text(s_state, "");
        lv_bar_set_value(s_bar, 0, LV_ANIM_OFF);
        return;
    }
    if (!connected) {
        lv_label_set_text(s_url, "Not connected");
        lv_label_set_text(s_pin, "");
        lv_label_set_text(s_hint, wifi_mgr_is_enabled() ? "Waiting for Wi-Fi..." : "Wi-Fi is off.");
        lv_label_set_text(s_state, "");
        lv_bar_set_value(s_bar, 0, LV_ANIM_OFF);
        return;
    }
    if (!live) {
        lv_label_set_text(s_hint, s_held ? "Microphone could not start" : "Server could not start");
        return;
    }
    lv_label_set_text_fmt(s_url, "http://%s/walkie", st.ip);
    lv_label_set_text_fmt(s_pin, "PIN  %s", file_server_pin());
    lv_label_set_text(s_hint, "Open the address in a browser and press Listen.");
    lv_label_set_text_fmt(s_state, LV_SYMBOL_AUDIO "  %d listening", walkie_listeners());
    lv_bar_set_value(s_bar, walkie_level(), LV_ANIM_ON);
}

void ui_walkie_build(void)
{
    s_scr = new_screen();
    lv_obj_t *col = page(s_scr, "Walkie", leave);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *r = row(col, LV_SYMBOL_AUDIO "  Walkie");
    s_sw = lv_switch_create(r);
    lv_obj_add_event_cb(s_sw, on_switch, LV_EVENT_VALUE_CHANGED, NULL);
    s_url = lv_label_create(col);
    lv_obj_set_style_text_font(s_url, glass_font(22), 0);
    lv_obj_set_style_text_color(s_url, lv_color_hex(GL_TEXT), 0);
    s_pin = lv_label_create(col);
    lv_obj_set_style_text_font(s_pin, glass_font(48), 0);

    lv_obj_t *mic = lv_label_create(col);
    lv_label_set_text(mic, LV_SYMBOL_AUDIO "  Microphone");
    s_bar = lv_bar_create(col);
    lv_obj_set_size(s_bar, 320, 22);
    lv_bar_set_range(s_bar, 0, 100);
    lv_obj_set_style_bg_color(s_bar, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_border_width(s_bar, 1, 0);
    lv_obj_set_style_border_color(s_bar, lv_color_hex(GL_MARK), 0);
    lv_obj_set_style_bg_color(s_bar, lv_color_hex(GL_TEXT), LV_PART_INDICATOR);
    s_state = lv_label_create(col);

    s_hint = small_label(col);
    lv_obj_set_width(s_hint, LV_PCT(100));
    lv_label_set_long_mode(s_hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_hint, LV_TEXT_ALIGN_CENTER, 0);
    s_wifi_btn = pill_button(col, LV_SYMBOL_WIFI "  Wi-Fi settings", LV_PCT(100), 60);
    lv_obj_add_event_cb(s_wifi_btn, on_wifi, LV_EVENT_CLICKED, NULL);
    build_ask();
}

void ui_walkie_open(void)
{
    s_bg = false;  // on its own screen again
    if (s_on) lv_obj_add_state(s_sw, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_sw, LV_STATE_CHECKED);
    refresh();
    go(s_scr, true);
}

void ui_walkie_remote(bool on, int minutes)
{
    s_remote_min = minutes < 0 ? 0 : minutes;
    s_remote_req = on ? 1 : 2;
}

void ui_walkie_tick(lv_obj_t *act)
{
    static uint32_t n;
    int req = s_remote_req;
    if (req) {
        s_remote_req = 0;
        if (req == 1) {
            set_on(true);
            s_bg = act != s_scr;  // keeps streaming in the background, screen untouched
            s_remote_until = s_remote_min ? esp_timer_get_time() + (int64_t)s_remote_min * 60000000 : 0;
            ESP_LOGI("walkie", "MCP: live listening on%s", s_remote_until ? " (time limit)" : "");
        } else {
            set_on(false);
            s_remote_until = 0;
            ESP_LOGI("walkie", "MCP: live listening off");
        }
    }
    if (s_remote_until && esp_timer_get_time() >= s_remote_until) {  // time limit reached
        s_remote_until = 0;
        set_on(false);
        ESP_LOGI("walkie", "MCP: live listening stopped (time limit)");
    }
    if (++n % 2) return;  // ~400 ms
    if (act == s_scr) refresh();
    else if (s_bg) run();  // background: follow Wi-Fi (stops if it drops, restarts when it is back)
}

bool ui_walkie_active(void) { return s_on && walkie_is_active(); }

const char *ui_walkie_state(char *buf, int len)
{
    if (!s_on) return "OFF";
    if (!walkie_is_active()) return "STARTING";
    int n = walkie_listeners();
    if (n <= 0) return "ON";
    snprintf(buf, len, "LIVE %d", n);
    return buf;
}
