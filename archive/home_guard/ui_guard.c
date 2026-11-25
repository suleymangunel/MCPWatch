// "Guard" app: home motion (Wi-Fi) + sound watcher, and the MCP connection info.
#include "ui_guard.h"

#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "guard.h"
#include "mcp_server.h"
#include "ui_common.h"
#include "wifi_mgr.h"

static lv_obj_t *s_scr, *s_state, *s_sw, *s_swm, *s_sws, *s_mbar, *s_mlbl, *s_sbar, *s_slbl, *s_sum, *s_calm, *s_cals,
    *s_calmsg, *s_mcp;

static void on_back(lv_event_t *e) { (void)e; ui_go_desktop(); }
static void on_switch(lv_event_t *e)
{
    guard_set_enabled(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}
static void on_sensor(lv_event_t *e)
{
    (void)e;
    guard_set_sensors(lv_obj_has_state(s_swm, LV_STATE_CHECKED), lv_obj_has_state(s_sws, LV_STATE_CHECKED));
}
static void on_cal(lv_event_t *e)
{
    guard_cal_t kind = (guard_cal_t)(intptr_t)lv_event_get_user_data(e);
    if (guard_calibrating() == kind) guard_calibrate_cancel();
    else if (guard_calibrating() == GUARD_CAL_NONE) guard_calibrate_start(kind);
}

static lv_obj_t *bar(lv_obj_t *parent, uint32_t col)
{
    lv_obj_t *b = lv_bar_create(parent);
    lv_obj_set_size(b, LV_PCT(100), 16);
    lv_bar_set_range(b, 0, 100);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x2c2c2e), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(col), LV_PART_INDICATOR);
    return b;
}

static void refresh(void)
{
    wifi_mgr_status_t w;
    wifi_mgr_get_status(&w);
    bool run = guard_running();
    if (run) lv_obj_add_state(s_sw, LV_STATE_CHECKED);
    else if (!guard_enabled()) lv_obj_remove_state(s_sw, LV_STATE_CHECKED);

    float m, mt, s, st;
    bool cal;
    guard_live(&m, &mt, &s, &st, &cal);
    gl_summary_t sum = guard_summary(60);
    bool active = run && (sum.motion_now || sum.sound_now);

    bool um, us;
    guard_sensors(&um, &us);
    if (run) {
        lv_label_set_text(s_state, active ? LV_SYMBOL_EYE_OPEN "  ACTIVITY" : LV_SYMBOL_EYE_OPEN "  WATCHING");
        lv_obj_set_style_text_color(s_state, lv_color_hex(active ? C_WARN : C_GOOD), 0);
    } else if (guard_enabled() && !um && !us) {
        lv_label_set_text(s_state, LV_SYMBOL_WARNING "  Turn on motion or sound");
        lv_obj_set_style_text_color(s_state, lv_color_hex(C_WARN), 0);
    } else if (guard_enabled()) {
        lv_label_set_text(s_state, LV_SYMBOL_WIFI "  Waiting for Wi-Fi");
        lv_obj_set_style_text_color(s_state, lv_color_hex(C_DIM), 0);
    } else {
        lv_label_set_text(s_state, LV_SYMBOL_EYE_CLOSE "  OFF");
        lv_obj_set_style_text_color(s_state, lv_color_hex(C_DIM), 0);
    }
    if (um) lv_obj_add_state(s_swm, LV_STATE_CHECKED); else lv_obj_remove_state(s_swm, LV_STATE_CHECKED);
    if (us) lv_obj_add_state(s_sws, LV_STATE_CHECKED); else lv_obj_remove_state(s_sws, LV_STATE_CHECKED);

    if (um && run) {
        int mv = mt > 0 ? (int)(m / (mt * 2) * 100) : 0;   // threshold at the middle
        lv_bar_set_value(s_mbar, mv > 100 ? 100 : mv, LV_ANIM_ON);
        lv_label_set_text_fmt(s_mlbl, "%.1f  (threshold %.1f%s)", (double)m, (double)mt, cal ? "" : ", auto");
    } else {
        lv_bar_set_value(s_mbar, 0, LV_ANIM_OFF);
        lv_label_set_text(s_mlbl, um ? "-" : "Off");
    }
    if (us && run) {
        int sv = (int)((s + 80) * 100 / 60);                 // -80..-20 dBFS
        lv_bar_set_value(s_sbar, sv < 0 ? 0 : sv > 100 ? 100 : sv, LV_ANIM_ON);
        lv_label_set_text_fmt(s_slbl, "%.0f dB  (threshold %.0f dB%s)", (double)s, (double)st,
                              guard_sound_calibrated() ? "" : ", auto");
    } else {
        lv_bar_set_value(s_sbar, 0, LV_ANIM_OFF);
        lv_label_set_text(s_slbl, us ? "-" : "Off");
    }

    char lm[16] = "-", ls[16] = "-";
    struct tm t;
    if (sum.last_motion) { time_t x = (time_t)sum.last_motion; localtime_r(&x, &t); strftime(lm, sizeof(lm), "%H:%M", &t); }
    if (sum.last_sound) { time_t x = (time_t)sum.last_sound; localtime_r(&x, &t); strftime(ls, sizeof(ls), "%H:%M", &t); }
    lv_label_set_text_fmt(s_sum, "Last hour: motion %d min, sound %d min\nLast motion %s   Last sound %s",
                          sum.motion_minutes, sum.sound_minutes, lm, ls);

    // calibration buttons
    guard_cal_t ck = guard_calibrating();
    int left = guard_calibrate_left(), step = guard_calibrate_step();
    static const char *mwhat[] = {"", "Get ready: STILL", "Stay STILL", "Get ready: MOVE", "Keep MOVING",
                                  "Get ready: STILL", "Stay STILL"};
    lv_obj_t *lm_ = lv_obj_get_child(s_calm, 0), *ls_ = lv_obj_get_child(s_cals, 0);
    if (ck == GUARD_CAL_MOTION) lv_label_set_text_fmt(lm_, "%d/3  %s  %d s", (step + 1) / 2, mwhat[step], left);
    else lv_label_set_text(lm_, guard_motion_calibrated() ? "Calibrate motion  " LV_SYMBOL_OK : "Calibrate motion (75 s)");
    if (ck == GUARD_CAL_SOUND) lv_label_set_text_fmt(ls_, "%s  %d s", step == 1 ? "Get ready: SILENT" : "Stay SILENT", left);
    else lv_label_set_text(ls_, guard_sound_calibrated() ? "Calibrate sound  " LV_SYMBOL_OK : "Calibrate sound (25 s)");
    lv_obj_set_style_bg_color(s_calm, lv_color_hex(ck == GUARD_CAL_MOTION ? (step == 4 ? C_WARN : C_GOOD) : C_ACCENT), 0);
    lv_obj_set_style_bg_color(s_cals, lv_color_hex(ck == GUARD_CAL_SOUND ? C_GOOD : C_ACCENT), 0);
    bool can_m = run && um && (ck == GUARD_CAL_NONE || ck == GUARD_CAL_MOTION);
    bool can_s = run && us && (ck == GUARD_CAL_NONE || ck == GUARD_CAL_SOUND);
    if (can_m) lv_obj_remove_state(s_calm, LV_STATE_DISABLED); else lv_obj_add_state(s_calm, LV_STATE_DISABLED);
    if (can_s) lv_obj_remove_state(s_cals, LV_STATE_DISABLED); else lv_obj_add_state(s_cals, LV_STATE_DISABLED);
    const char *msg = guard_calibrate_msg();
    lv_label_set_text(s_calmsg, ck ? "Tap the button again to cancel" : msg[0] ? msg :
                      "Motion: beep - 5 s - 20 s still / beep - 5 s - 20 s moving / beep - 5 s - 20 s still / 3 beeps.\n"
                      "Sound: beep - 5 s - 20 s silent / 3 beeps.");

    lv_label_set_text_fmt(s_mcp, "MCP server\nhttp://%s/mcp\nToken: %s", w.ip[0] ? w.ip : "-", mcp_token());
}

void ui_guard_build(void)
{
    s_scr = new_screen();
    lv_obj_t *col = page(s_scr, "Guard", on_back);
    s_state = lv_label_create(col);
    lv_obj_set_style_text_font(s_state, &lv_font_montserrat_26, 0);

    lv_obj_t *r = row(col, "Watch the home");
    s_sw = lv_switch_create(r);
    lv_obj_add_event_cb(s_sw, on_switch, LV_EVENT_VALUE_CHANGED, NULL);

    // motion card
    lv_obj_t *c = card(col);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *rm = row(c, "Motion (Wi-Fi)");
    s_swm = lv_switch_create(rm);
    lv_obj_add_event_cb(s_swm, on_sensor, LV_EVENT_VALUE_CHANGED, NULL);
    s_mlbl = small_label(c);
    s_mbar = bar(c, C_WARN);
    s_calm = pill_button(c, "Calibrate motion (75 s)", LV_PCT(100), 56);
    lv_obj_add_event_cb(s_calm, on_cal, LV_EVENT_CLICKED, (void *)(intptr_t)GUARD_CAL_MOTION);

    // sound card
    c = card(col);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *rs = row(c, "Sound (mic)");
    s_sws = lv_switch_create(rs);
    lv_obj_add_event_cb(s_sws, on_sensor, LV_EVENT_VALUE_CHANGED, NULL);
    s_slbl = small_label(c);
    s_sbar = bar(c, C_ACCENT);
    s_cals = pill_button(c, "Calibrate sound (25 s)", LV_PCT(100), 56);
    lv_obj_add_event_cb(s_cals, on_cal, LV_EVENT_CLICKED, (void *)(intptr_t)GUARD_CAL_SOUND);

    s_calmsg = small_label(col);
    lv_obj_set_width(s_calmsg, LV_PCT(100));
    lv_label_set_long_mode(s_calmsg, LV_LABEL_LONG_WRAP);

    c = card(col);
    s_sum = small_label(c);
    lv_obj_set_style_text_color(s_sum, lv_color_white(), 0);

    c = card(col);
    s_mcp = small_label(c);
    lv_obj_set_style_text_color(s_mcp, lv_color_white(), 0);

    lv_obj_t *hint = small_label(col);
    lv_label_set_text(hint, "Best on the charger: Wi-Fi stays on while the guard watches. "
                            "Motion = Wi-Fi signal disturbance between the router and the watch.");
    swipe_back(s_scr, NULL);
}

void ui_guard_open(void)
{
    refresh();
    go(s_scr, true);
}

void ui_guard_tick(lv_obj_t *act)
{
    static uint32_t n;
    if (act == s_scr && ++n % 2 == 0) refresh();
}
