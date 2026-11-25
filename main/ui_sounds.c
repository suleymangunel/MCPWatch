// Settings > System Sounds: master volume (every sound), the screenshot shutter and
// the Morse code played while the watch checks for messages, with their own volume.
#include "ui_sounds.h"

#include "alert.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "glass_theme.h"
#include "settings.h"
#include "ui_common.h"

#define MORSE_TEXT "CQ"  // radio operators' "calling anyone": the watch is looking for messages

static lv_obj_t *s_morse_t;
static lv_obj_t *s_scr, *s_shot, *s_morse, *s_vol, *s_vol_lbl, *s_mst, *s_mst_lbl;

static void sync(void)
{
    if (settings_get_i32("snd_shot", 1)) lv_obj_add_state(s_shot, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_shot, LV_STATE_CHECKED);
    if (settings_get_i32("snd_morse", 1)) lv_obj_add_state(s_morse, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_morse, LV_STATE_CHECKED);
    if (settings_get_i32("snd_morse_t", 0)) lv_obj_add_state(s_morse_t, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_morse_t, LV_STATE_CHECKED);
    int v = alert_sys_volume();
    lv_slider_set_value(s_vol, v, LV_ANIM_OFF);
    lv_label_set_text_fmt(s_vol_lbl, "System sounds:  %d %%%s", v, v == 0 ? "  (muted)" : "");
    int m = alert_master_volume();
    lv_slider_set_value(s_mst, m, LV_ANIM_OFF);
    lv_label_set_text_fmt(s_mst_lbl, "Master volume:  %d %%%s", m, m == 0 ? "  (all muted)" : "");
}

static void on_sw(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target_obj(e);
    settings_set_i32(sw == s_shot ? "snd_shot" : sw == s_morse_t ? "snd_morse_t" : "snd_morse",
                     lv_obj_has_state(sw, LV_STATE_CHECKED));
}

static void on_vol(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target_obj(e);
    int v = lv_slider_get_value(sl);
    bool master = sl == s_mst;
    if (master) lv_label_set_text_fmt(s_mst_lbl, "Master volume:  %d %%%s", v, v == 0 ? "  (all muted)" : "");
    else lv_label_set_text_fmt(s_vol_lbl, "System sounds:  %d %%%s", v, v == 0 ? "  (muted)" : "");
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) settings_set_i32(master ? "snd_master" : "snd_vol", v);
}

static lv_obj_t *slider(lv_obj_t *col)
{
    lv_obj_t *sl = lv_slider_create(col);
    lv_obj_set_width(sl, LV_PCT(90));
    lv_slider_set_range(sl, 0, 100);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_color(sl, lv_color_hex(GL_TEXT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(GL_TEXT), LV_PART_KNOB);
    lv_obj_add_event_cb(sl, on_vol, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(sl, on_vol, LV_EVENT_RELEASED, NULL);
    return sl;
}

static void test_task(void *arg)
{
    (void)arg;
    alert_shutter();
    vTaskDelay(pdMS_TO_TICKS(300));
    alert_morse_async(MORSE_TEXT);
    vTaskDelay(pdMS_TO_TICKS(400));
    alert_message_async();  // plays after the Morse call
    vTaskDelete(NULL);
}

static void on_test(lv_event_t *e)
{
    (void)e;
    xTaskCreatePinnedToCore(test_task, "sndtest", 3072, NULL, 4, NULL, 1);
}

static void on_back(lv_event_t *e) { (void)e; ui_go_settings(); }

void ui_sounds_build(void)
{
    s_scr = new_screen();
    lv_obj_t *col = page(s_scr, "System Sounds", on_back);
    // master: every sound of the watch (alarms, timers, beeps, system sounds)
    s_mst_lbl = lv_label_create(col);
    s_mst = slider(col);
    lv_obj_t *r = row(col, LV_SYMBOL_IMAGE "  Screenshot");
    s_shot = lv_switch_create(r);
    lv_obj_add_event_cb(s_shot, on_sw, LV_EVENT_VALUE_CHANGED, NULL);
    r = row(col, LV_SYMBOL_DOWNLOAD "  MCP sounds");
    s_morse = lv_switch_create(r);
    lv_obj_add_event_cb(s_morse, on_sw, LV_EVENT_VALUE_CHANGED, NULL);
    r = row(col, "Morse on timed checks");
    s_morse_t = lv_switch_create(r);
    lv_obj_add_event_cb(s_morse_t, on_sw, LV_EVENT_VALUE_CHANGED, NULL);
    s_vol_lbl = lv_label_create(col);
    s_vol = slider(col);
    lv_obj_t *t = pill_button(col, LV_SYMBOL_PLAY "  Test", LV_PCT(100), 58);
    lv_obj_add_event_cb(t, on_test, LV_EVENT_CLICKED, NULL);
    lv_obj_t *h = small_label(col);
    lv_obj_set_width(h, LV_PCT(100));
    lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
    lv_label_set_text(h, "Screenshot: a camera shutter when BOOT is held for 2 s.\n"
                         "MCP sounds: \"CQ\" in Morse code (-.-. --.-, the radio call for "
                         "\"anyone there?\") each time the watch looks for Claude Code messages, "
                         "and a chime with the vibration when a message arrives.\n"
                         "Morse on timed checks: the Morse call also when the watch wakes by "
                         "itself for a timed check (Sleep between checks) - off: those stay silent.\n"
                         "Master volume sets every sound of the watch: alarms, timers, beeps and "
                         "these system sounds. System sounds volume is a share of it.");
    swipe_back(s_scr, ui_settings_screen());
}

void ui_sounds_open(void)
{
    sync();
    go(s_scr, true);
}
