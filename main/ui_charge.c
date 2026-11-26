#include "ui_charge.h"

#include <stdint.h>
#include <stdio.h>

#include "glass_theme.h"
#include "power.h"
#include "settings.h"
#include "ui_common.h"

static lv_obj_t *s_scr, *s_state, *s_btn[3], *s_hint;
static const char *const NAMES[3] = {"Normal (100 %)", "Limit (~80 %)", "Off (no charging)"};
static const char *const HINTS[3] = {
    "Charges to full (4.2 V) when USB is plugged in.",
    "Extends the battery's life. A lithium battery ages fastest when it is kept full at high voltage "
    "(4.2 V): the cells wear more at that stress. Limit stops charging at 4.0 V (about 80 %), so the "
    "battery is never held at full voltage - helpful when the watch often sits on USB. "
    "On USB it then stays between about 70 and 80 %: the charger starts again only below ~3.9 V.",
    "No charging: the watch runs from USB and the battery stays where it is. "
    "Do not forget it: the battery will run down."};

static int mode(void) { return settings_get_i32("chg_mode", POWER_CHARGE_NORMAL); }

void ui_charge_apply_saved(void) { power_set_charge_mode((power_charge_mode_t)mode()); }

static void show_mode(void)
{
    int m = mode();
    for (int i = 0; i < 3; i++) {
        bool sel = i == m;
        lv_obj_set_style_bg_color(s_btn[i], lv_color_hex(sel ? C_ACCENT : C_CARD), 0);
        lv_obj_set_style_text_color(s_btn[i], lv_color_hex(sel ? 0xe0f4ff : GL_TEXT), 0);
        lv_label_set_text_fmt(lv_obj_get_child(s_btn[i], 0), "%s  %s", sel ? LV_SYMBOL_OK : "  ", NAMES[i]);
    }
    lv_label_set_text(s_hint, HINTS[m]);
}

static void on_mode(lv_event_t *e)
{
    int m = (int)(intptr_t)lv_event_get_user_data(e);
    settings_set_i32("chg_mode", m);
    power_set_charge_mode((power_charge_mode_t)m);
    show_mode();
}

static void refresh(void)
{
    power_status_t p = {0};
    if (power_read(&p) != ESP_OK) {
        lv_label_set_text(s_state, "Power chip not readable");
        return;
    }
    if (p.charging && p.charge_target_mv && p.battery_mv + 30 >= p.charge_target_mv) p.charging = false;  // at/above the limit
    const char *st = p.charging ? power_stage_str(p.stage)
                     : !p.usb_present ? "on battery"
                     : mode() == POWER_CHARGE_OFF ? "USB, charging off"
                     : "USB, not charging (full / limit reached)";
    lv_label_set_text_fmt(s_state, "%s %d %%   %u mV\nPMIC gauge %d %%\n%s%s\nUSB %s\nCharger %s, stops at %u mV",
                          LV_SYMBOL_BATTERY_FULL, p.percent, (unsigned)p.battery_mv, p.gauge_percent, p.charging ? LV_SYMBOL_CHARGE " " : "", st,
                          p.usb_present ? "connected" : "not connected", p.charger_enabled ? "on" : "off",
                          (unsigned)p.charge_target_mv);
}

static void on_back(lv_event_t *e) { (void)e; ui_go_settings(); }  // Charge is under Settings

void ui_charge_build(void)
{
    s_scr = new_screen();
    lv_obj_t *col = page(s_scr, "Charge", on_back);
    lv_obj_t *c = card(col);
    s_state = lv_label_create(c);
    lv_obj_set_width(s_state, LV_PCT(100));
    lv_label_set_long_mode(s_state, LV_LABEL_LONG_WRAP);
    lv_obj_t *t = small_label(col);
    lv_label_set_text(t, "CHARGING MODE");
    for (int i = 0; i < 3; i++) {
        s_btn[i] = pill_button(col, NAMES[i], LV_PCT(100), 58);
        lv_obj_add_event_cb(s_btn[i], on_mode, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    s_hint = small_label(col);
    lv_obj_set_width(s_hint, LV_PCT(100));
    lv_label_set_long_mode(s_hint, LV_LABEL_LONG_WRAP);
    swipe_back(s_scr, ui_settings_screen());
    show_mode();
}

void ui_charge_open(void)
{
    show_mode();
    refresh();
    go(s_scr, true);
}

void ui_charge_tick(lv_obj_t *act)
{
    static uint32_t n;
    if (act == s_scr && ++n % 5 == 0) refresh();  // ~1 s
}
