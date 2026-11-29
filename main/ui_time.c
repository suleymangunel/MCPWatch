#include "esp_attr.h"
#include "ui_time.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "alert.h"
#include "display.h"
#include "timekeeper.h"
#include "ui.h"
#include "glass_theme.h"
#include "ui_common.h"

static const char *DAY_SHORT[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
static const char *MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                               "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
#define YEAR0 2026
#define YEARS 6

static lv_obj_t *s_menu, *s_menu_info, *s_menu_clock;  // clock: HH:MM:SS at the top of the menu
static lv_obj_t *s_al, *s_al_list;
static lv_obj_t *s_ae, *s_ae_h, *s_ae_m, *s_ae_day[7], *s_ae_note, *s_ae_del;
static lv_obj_t *s_sw, *s_sw_time, *s_sw_btn1, *s_sw_btn2, *s_sw_laps;
static lv_obj_t *s_tm, *s_tm_pick, *s_tm_h, *s_tm_m, *s_tm_s, *s_tm_run, *s_tm_left, *s_tm_arc, *s_tm_pause;
static lv_obj_t *s_rl, *s_rl_list;
static lv_obj_t *s_re, *s_re_d, *s_re_mo, *s_re_y, *s_re_h, *s_re_mi, *s_re_text, *s_re_del;
static lv_obj_t *s_tx, *s_tx_ta;
static lv_obj_t *s_ring, *s_ring_title, *s_ring_sub, *s_ring_snooze;

static int s_edit_alarm = -1;      // slot being edited
static int s_edit_rem = -1;
static char s_rem_text[TK_TEXT_MAX];
static tk_event_t s_ring_ev;
static bool s_ringing;
static lv_obj_t *s_ring_return;
static int64_t s_laps[20];
static int s_nlaps;

/* ---------- helpers ---------- */

static lv_obj_t *roller(lv_obj_t *parent, const char *opts, int w)
{
    lv_obj_t *r = lv_roller_create(parent);
    lv_roller_set_options(r, opts, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_visible_row_count(r, 3);
    lv_obj_set_width(r, w);
    lv_obj_set_style_text_font(r, glass_font(26), 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_text_color(r, lv_color_hex(C_DIM), 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(C_ACCENT), LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, lv_color_hex(GL_TEXT), LV_PART_SELECTED);
    return r;
}

static char *num_opts(int from, int to)
{
    static EXT_RAM_BSS_ATTR char buf[6][200];
    static int k;
    char *b = buf[k++ % 6];
    int n = 0;
    for (int i = from; i <= to; i++) n += snprintf(b + n, 200 - n, "%02d%s", i, i < to ? "\n" : "");
    return b;
}

static lv_obj_t *top_bar(lv_obj_t *scr, const char *title, lv_event_cb_t back, lv_event_cb_t plus)
{
    lv_obj_t *b = pill_button(scr, LV_SYMBOL_LEFT, 64, 52);
    lv_obj_align(b, LV_ALIGN_TOP_LEFT, 34, 28);
    lv_obj_add_event_cb(b, back, LV_EVENT_CLICKED, NULL);
    lv_obj_t *t = lv_label_create(scr);
    lv_label_set_text(t, title);
    lv_obj_set_style_text_font(t, glass_font(26), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 34);
    if (plus) {
        lv_obj_t *p = pill_button(scr, LV_SYMBOL_PLUS, 64, 52);
        lv_obj_align(p, LV_ALIGN_TOP_RIGHT, -34, 28);
        lv_obj_add_event_cb(p, plus, LV_EVENT_CLICKED, NULL);
    }
    return t;
}

static lv_obj_t *list_box(lv_obj_t *scr)
{
    lv_obj_t *l = lv_obj_create(scr);
    lv_obj_set_size(l, 380, 390);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 92);
    lv_obj_set_style_bg_opa(l, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(l, 0, 0);
    lv_obj_set_style_pad_all(l, 2, 0);
    lv_obj_set_style_pad_row(l, 8, 0);
    lv_obj_set_flex_flow(l, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(l, LV_DIR_VER);
    lv_obj_set_style_text_color(l, lv_color_hex(GL_TEXT), 0);
    return l;
}

static void days_text(uint8_t d, char *out, int len)
{
    if (d == 0) { snprintf(out, len, "Once"); return; }
    if (d == 0x7F) { snprintf(out, len, "Every day"); return; }
    if (d == 0x1F) { snprintf(out, len, "Mon-Fri"); return; }
    if (d == 0x60) { snprintf(out, len, "Weekend"); return; }
    int n = 0;
    out[0] = 0;
    for (int i = 0; i < 7; i++) {
        if (d & (1 << i)) n += snprintf(out + n, len - n, "%s%s", n ? " " : "", DAY_SHORT[i]);
    }
}

static void fmt_hms(int64_t s, char *out, int len)
{
    if (s < 0) s = 0;
    if (s >= 3600) snprintf(out, len, "%d:%02d:%02d", (int)(s / 3600), (int)(s / 60 % 60), (int)(s % 60));
    else snprintf(out, len, "%02d:%02d", (int)(s / 60), (int)(s % 60));
}

static void on_to_menu(lv_event_t *e);

/* ---------- menu ---------- */

static void on_menu_back(lv_event_t *e) { (void)e; ui_go_desktop(); }
static void on_face(lv_event_t *e);
static void open_alarms(void);
static void open_sw(void);
static void open_timer(void);
static void open_reminders(void);
static void on_alarms(lv_event_t *e) { (void)e; open_alarms(); }
static void on_sw(lv_event_t *e) { (void)e; open_sw(); }
static void on_tm(lv_event_t *e) { (void)e; open_timer(); }
static void on_rem(lv_event_t *e) { (void)e; open_reminders(); }

static lv_obj_t *menu_button(lv_obj_t *col, const char *text, lv_event_cb_t cb)
{
    lv_obj_t *b = pill_button(col, text, LV_PCT(100), 58);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

static void menu_clock(void)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char b[12];
    snprintf(b, sizeof(b), "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
    if (strcmp(lv_label_get_text(s_menu_clock), b)) {
        lv_label_set_text(s_menu_clock, b);
        lv_label_set_text(lv_obj_get_child(lv_obj_get_parent(s_menu_clock), 0), b);  // shadow
    }
}

static void refresh_menu(void)
{
    menu_clock();
    char a[16] = "", t[24] = "";
    ui_time_next_alarm_text(a, sizeof(a));
    int32_t left = tk_timer_left(time(NULL));
    if (left >= 0) fmt_hms(left, t, sizeof(t));
    lv_label_set_text_fmt(s_menu_info, "Next alarm: %s\nTimer: %s%s\nStopwatch: %s", a[0] ? a : "none",
                          left >= 0 ? t : "off", tk_timer_paused() ? " (paused)" : "",
                          tk_sw_running() ? "running" : (tk_sw_elapsed_ms() ? "stopped" : "off"));
}

static void build_menu(void)
{
    s_menu = new_screen();
    lv_obj_t *col = page(s_menu, "Time", on_menu_back);
    // live clock on top, with the glass shadow under it
    lv_obj_t *cb = lv_obj_create(col);
    lv_obj_remove_style_all(cb);
    lv_obj_set_size(cb, LV_PCT(100), 60);
    lv_obj_remove_flag(cb, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *sh = lv_label_create(cb);
    lv_obj_set_style_text_font(sh, glass_font(48), 0);
    lv_obj_set_style_text_color(sh, lv_color_hex(GL_SHADOW), 0);
    lv_obj_align(sh, LV_ALIGN_CENTER, 3, 4);
    s_menu_clock = lv_label_create(cb);
    lv_obj_set_style_text_font(s_menu_clock, glass_font(48), 0);
    lv_obj_set_style_text_color(s_menu_clock, lv_color_hex(GL_TEXT), 0);
    lv_obj_align(s_menu_clock, LV_ALIGN_CENTER, 0, 0);
    lv_label_set_text(s_menu_clock, "");
    lv_label_set_text(sh, "");
    menu_button(col, LV_SYMBOL_HOME "  Watch face", on_face);
    menu_button(col, LV_SYMBOL_BELL "  Alarms", on_alarms);
    menu_button(col, LV_SYMBOL_PLAY "  Stopwatch", on_sw);
    menu_button(col, LV_SYMBOL_LOOP "  Timer", on_tm);
    menu_button(col, LV_SYMBOL_LIST "  Reminders", on_rem);
    lv_obj_t *c = card(col);
    s_menu_info = small_label(c);
    lv_obj_set_style_text_color(s_menu_info, lv_color_hex(GL_TEXT), 0);
}

static void on_to_menu(lv_event_t *e) { (void)e; refresh_menu(); go(s_menu, false); }

/* ---------- alarms ---------- */

static void open_alarm_edit(int slot);

static void on_alarm_row(lv_event_t *e) { open_alarm_edit((int)(intptr_t)lv_event_get_user_data(e)); }

static void on_alarm_switch(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    tk_alarms()[i].enabled = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    tk_alarms()[i].last = 0;
    tk_alarms_save();
}

static void fill_alarms(void)
{
    lv_obj_clean(s_al_list);
    tk_alarm_t *a = tk_alarms();
    int shown = 0;
    for (int i = 0; i < TK_MAX_ALARMS; i++) {
        if (!a[i].used) continue;
        shown++;
        lv_obj_t *r = card(s_al_list);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, on_alarm_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *t = lv_label_create(r);
        lv_obj_set_style_text_font(t, glass_font(48), 0);
        lv_label_set_text_fmt(t, "%02d:%02d", a[i].hour, a[i].minute);
        lv_obj_align(t, LV_ALIGN_TOP_LEFT, 0, 0);
        char d[40];
        days_text(a[i].days, d, sizeof(d));
        lv_obj_t *dl = lv_label_create(r);
        lv_label_set_text(dl, d);
        lv_obj_set_style_text_color(dl, lv_color_hex(C_DIM), 0);
        lv_obj_set_style_text_font(dl, glass_font(18), 0);
        lv_obj_align(dl, LV_ALIGN_TOP_LEFT, 2, 58);
        lv_obj_t *sw = lv_switch_create(r);
        lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 0);
        if (a[i].enabled) lv_obj_add_state(sw, LV_STATE_CHECKED);
        lv_obj_add_event_cb(sw, on_alarm_switch, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
    }
    if (!shown) {
        lv_obj_t *l = small_label(s_al_list);
        lv_label_set_text(l, "No alarms. Tap + to add one.");
    }
}

static void on_alarm_add(lv_event_t *e)
{
    (void)e;
    for (int i = 0; i < TK_MAX_ALARMS; i++) {
        if (!tk_alarms()[i].used) { open_alarm_edit(i); return; }
    }
}

static void open_alarms(void)
{
    fill_alarms();
    go(s_al, true);
}

static void build_alarms(void)
{
    s_al = new_screen();
    lv_obj_remove_flag(s_al, LV_OBJ_FLAG_SCROLLABLE);
    top_bar(s_al, "Alarms", on_to_menu, on_alarm_add);
    s_al_list = list_box(s_al);
}

static void update_day_note(void)
{
    uint8_t d = 0;
    for (int i = 0; i < 7; i++) if (lv_obj_has_state(s_ae_day[i], LV_STATE_CHECKED)) d |= 1 << i;
    char t[40];
    days_text(d, t, sizeof(t));
    lv_label_set_text(s_ae_note, t);
}

static void on_day_toggle(lv_event_t *e) { (void)e; update_day_note(); }

static void open_alarm_edit(int slot)
{
    s_edit_alarm = slot;
    tk_alarm_t *a = &tk_alarms()[slot];
    int h = a->used ? a->hour : 7, m = a->used ? a->minute : 0;
    lv_roller_set_selected(s_ae_h, h, LV_ANIM_OFF);
    lv_roller_set_selected(s_ae_m, m, LV_ANIM_OFF);
    for (int i = 0; i < 7; i++) {
        bool on = a->used ? (a->days >> i) & 1 : i < 5;
        if (on) lv_obj_add_state(s_ae_day[i], LV_STATE_CHECKED);
        else lv_obj_remove_state(s_ae_day[i], LV_STATE_CHECKED);
    }
    update_day_note();
    if (a->used) lv_obj_remove_flag(s_ae_del, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_ae_del, LV_OBJ_FLAG_HIDDEN);
    go(s_ae, true);
}

static void on_ae_save(lv_event_t *e)
{
    (void)e;
    tk_alarm_t *a = &tk_alarms()[s_edit_alarm];
    a->used = a->enabled = true;
    a->hour = (uint8_t)lv_roller_get_selected(s_ae_h);
    a->minute = (uint8_t)lv_roller_get_selected(s_ae_m);
    a->days = 0;
    for (int i = 0; i < 7; i++) if (lv_obj_has_state(s_ae_day[i], LV_STATE_CHECKED)) a->days |= 1 << i;
    a->last = 0;
    tk_alarms_save();
    fill_alarms();
    go(s_al, false);
}

static void on_ae_delete(lv_event_t *e)
{
    (void)e;
    memset(&tk_alarms()[s_edit_alarm], 0, sizeof(tk_alarm_t));
    tk_alarms_save();
    fill_alarms();
    go(s_al, false);
}

static void on_ae_back(lv_event_t *e) { (void)e; go(s_al, false); }

static void build_alarm_edit(void)
{
    s_ae = new_screen();
    lv_obj_remove_flag(s_ae, LV_OBJ_FLAG_SCROLLABLE);
    top_bar(s_ae, "Alarm", on_ae_back, NULL);
    s_ae_h = roller(s_ae, num_opts(0, 23), 120);
    lv_obj_align(s_ae_h, LV_ALIGN_TOP_MID, -70, 92);
    s_ae_m = roller(s_ae, num_opts(0, 59), 120);
    lv_obj_align(s_ae_m, LV_ALIGN_TOP_MID, 70, 92);
    lv_obj_t *colon = lv_label_create(s_ae);
    lv_label_set_text(colon, ":");
    lv_obj_set_style_text_font(colon, glass_font(48), 0);
    lv_obj_align(colon, LV_ALIGN_TOP_MID, 0, 140);
    for (int i = 0; i < 7; i++) {
        lv_obj_t *b = lv_button_create(s_ae);
        lv_obj_set_size(b, 48, 48);
        lv_obj_set_style_radius(b, 24, 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CHECKABLE);
        lv_obj_set_style_bg_color(b, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(C_ACCENT), LV_STATE_CHECKED);
        lv_obj_align(b, LV_ALIGN_TOP_MID, (i - 3) * 52, 262);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, DAY_SHORT[i]);
        lv_obj_set_style_text_font(l, glass_font(18), 0);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, on_day_toggle, LV_EVENT_VALUE_CHANGED, NULL);
        s_ae_day[i] = b;
    }
    s_ae_note = small_label(s_ae);
    lv_obj_set_width(s_ae_note, 360);
    lv_obj_set_style_text_align(s_ae_note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_ae_note, LV_ALIGN_TOP_MID, 0, 318);
    s_ae_del = pill_button(s_ae, LV_SYMBOL_TRASH "  Delete", 160, 56);
    lv_obj_set_style_bg_color(s_ae_del, lv_color_hex(0x5a1d1d), 0);
    lv_obj_align(s_ae_del, LV_ALIGN_BOTTOM_MID, -84, -54);
    lv_obj_add_event_cb(s_ae_del, on_ae_delete, LV_EVENT_CLICKED, NULL);
    lv_obj_t *sv = pill_button(s_ae, LV_SYMBOL_OK "  Save", 160, 56);
    lv_obj_set_style_bg_color(sv, lv_color_hex(C_ACCENT), 0);
    lv_obj_align(sv, LV_ALIGN_BOTTOM_MID, 84, -54);
    lv_obj_add_event_cb(sv, on_ae_save, LV_EVENT_CLICKED, NULL);
}

/* ---------- stopwatch ---------- */

static void sw_buttons(void)
{
    bool run = tk_sw_running();
    lv_label_set_text(lv_obj_get_child(s_sw_btn1, 0), run ? "Stop" : "Start");
    lv_obj_set_style_bg_color(s_sw_btn1, lv_color_hex(run ? C_BAD : C_GOOD), 0);
    lv_label_set_text(lv_obj_get_child(s_sw_btn2, 0), run ? "Lap" : "Reset");
}

static void fmt_sw(int64_t ms, char *out, int len)
{
    int cs = (int)(ms / 10 % 100), s = (int)(ms / 1000 % 60), m = (int)(ms / 60000 % 60), h = (int)(ms / 3600000);
    if (h) snprintf(out, len, "%d:%02d:%02d.%02d", h, m, s, cs);
    else snprintf(out, len, "%02d:%02d.%02d", m, s, cs);
}

static void fill_laps(void)
{
    lv_obj_clean(s_sw_laps);
    for (int i = s_nlaps - 1; i >= 0; i--) {
        char t[24], d[24];
        fmt_sw(s_laps[i], t, sizeof(t));
        fmt_sw(s_laps[i] - (i ? s_laps[i - 1] : 0), d, sizeof(d));
        lv_obj_t *l = lv_label_create(s_sw_laps);
        lv_label_set_text_fmt(l, "Lap %d   %s   (+%s)", i + 1, t, d);
        lv_obj_set_style_text_font(l, glass_font(18), 0);
    }
}

static void on_sw1(lv_event_t *e)
{
    (void)e;
    if (tk_sw_running()) tk_sw_stop();
    else tk_sw_start();
    sw_buttons();
}

static void on_sw2(lv_event_t *e)
{
    (void)e;
    if (tk_sw_running()) {
        if (s_nlaps < 20) s_laps[s_nlaps++] = tk_sw_elapsed_ms();
    } else {
        tk_sw_reset();
        s_nlaps = 0;
    }
    fill_laps();
}

static void open_sw(void)
{
    sw_buttons();
    fill_laps();
    go(s_sw, true);
}

static void build_sw(void)
{
    s_sw = new_screen();
    lv_obj_remove_flag(s_sw, LV_OBJ_FLAG_SCROLLABLE);
    top_bar(s_sw, "Stopwatch", on_to_menu, NULL);
    s_sw_time = lv_label_create(s_sw);
    lv_obj_set_style_text_font(s_sw_time, glass_font(48), 0);
    lv_obj_align(s_sw_time, LV_ALIGN_TOP_MID, 0, 110);
    s_sw_btn1 = pill_button(s_sw, "Start", 160, 60);
    lv_obj_align(s_sw_btn1, LV_ALIGN_TOP_MID, -88, 190);
    lv_obj_add_event_cb(s_sw_btn1, on_sw1, LV_EVENT_CLICKED, NULL);
    s_sw_btn2 = pill_button(s_sw, "Reset", 160, 60);
    lv_obj_align(s_sw_btn2, LV_ALIGN_TOP_MID, 88, 190);
    lv_obj_add_event_cb(s_sw_btn2, on_sw2, LV_EVENT_CLICKED, NULL);
    s_sw_laps = lv_obj_create(s_sw);
    lv_obj_set_size(s_sw_laps, 360, 210);
    lv_obj_align(s_sw_laps, LV_ALIGN_TOP_MID, 0, 270);
    lv_obj_set_style_bg_opa(s_sw_laps, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_sw_laps, 0, 0);
    lv_obj_set_flex_flow(s_sw_laps, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_sw_laps, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_text_color(s_sw_laps, lv_color_hex(GL_TEXT), 0);
    lv_obj_set_scroll_dir(s_sw_laps, LV_DIR_VER);
}

/* ---------- countdown timer ---------- */

static void timer_view(void)
{
    bool set = tk_timer_left(time(NULL)) >= 0;
    if (set) {
        lv_obj_add_flag(s_tm_pick, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_tm_run, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(lv_obj_get_child(s_tm_pause, 0), tk_timer_paused() ? "Resume" : "Pause");
    } else {
        lv_obj_remove_flag(s_tm_pick, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_tm_run, LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_tm_start(lv_event_t *e)
{
    (void)e;
    uint32_t s = lv_roller_get_selected(s_tm_h) * 3600 + lv_roller_get_selected(s_tm_m) * 60 +
                 lv_roller_get_selected(s_tm_s);
    if (!s) return;
    tk_timer_start(s);
    timer_view();
}

static void on_tm_pause(lv_event_t *e)
{
    (void)e;
    if (tk_timer_paused()) tk_timer_resume();
    else tk_timer_pause();
    timer_view();
}

static void on_tm_cancel(lv_event_t *e)
{
    (void)e;
    tk_timer_cancel();
    timer_view();
}

static void open_timer(void)
{
    timer_view();
    go(s_tm, true);
}

static void build_timer(void)
{
    s_tm = new_screen();
    lv_obj_remove_flag(s_tm, LV_OBJ_FLAG_SCROLLABLE);
    top_bar(s_tm, "Timer", on_to_menu, NULL);

    s_tm_pick = lv_obj_create(s_tm);
    lv_obj_remove_style_all(s_tm_pick);
    lv_obj_set_size(s_tm_pick, 410, 390);
    lv_obj_align(s_tm_pick, LV_ALIGN_TOP_MID, 0, 92);
    const char *cap[] = {"h", "min", "s"};
    s_tm_h = roller(s_tm_pick, num_opts(0, 23), 110);
    s_tm_m = roller(s_tm_pick, num_opts(0, 59), 110);
    s_tm_s = roller(s_tm_pick, num_opts(0, 59), 110);
    lv_obj_t *rs[] = {s_tm_h, s_tm_m, s_tm_s};
    for (int i = 0; i < 3; i++) {
        lv_obj_align(rs[i], LV_ALIGN_TOP_MID, (i - 1) * 124, 30);
        lv_obj_t *c = lv_label_create(s_tm_pick);
        lv_label_set_text(c, cap[i]);
        lv_obj_set_style_text_color(c, lv_color_hex(C_DIM), 0);
        lv_obj_align(c, LV_ALIGN_TOP_MID, (i - 1) * 124, 0);
    }
    lv_roller_set_selected(s_tm_m, 5, LV_ANIM_OFF);
    lv_obj_t *st = pill_button(s_tm_pick, LV_SYMBOL_PLAY "  Start", 220, 60);
    lv_obj_set_style_bg_color(st, lv_color_hex(C_GOOD), 0);
    lv_obj_align(st, LV_ALIGN_TOP_MID, 0, 200);
    lv_obj_add_event_cb(st, on_tm_start, LV_EVENT_CLICKED, NULL);

    s_tm_run = lv_obj_create(s_tm);
    lv_obj_remove_style_all(s_tm_run);
    lv_obj_set_size(s_tm_run, 410, 390);
    lv_obj_align(s_tm_run, LV_ALIGN_TOP_MID, 0, 92);
    s_tm_arc = lv_arc_create(s_tm_run);
    lv_obj_set_size(s_tm_arc, 250, 250);
    lv_arc_set_rotation(s_tm_arc, 270);
    lv_arc_set_bg_angles(s_tm_arc, 0, 360);
    lv_arc_set_range(s_tm_arc, 0, 1000);
    lv_obj_remove_style(s_tm_arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(s_tm_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_color(s_tm_arc, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_tm_arc, lv_color_hex(0x2c2c2e), 0);
    lv_obj_align(s_tm_arc, LV_ALIGN_TOP_MID, 0, 0);
    s_tm_left = lv_label_create(s_tm_run);
    lv_obj_set_style_text_font(s_tm_left, glass_font(48), 0);
    lv_obj_align_to(s_tm_left, s_tm_arc, LV_ALIGN_CENTER, 0, 0);
    s_tm_pause = pill_button(s_tm_run, "Pause", 160, 56);
    lv_obj_align(s_tm_pause, LV_ALIGN_TOP_MID, -88, 270);
    lv_obj_add_event_cb(s_tm_pause, on_tm_pause, LV_EVENT_CLICKED, NULL);
    lv_obj_t *cn = pill_button(s_tm_run, "Cancel", 160, 56);
    lv_obj_set_style_bg_color(cn, lv_color_hex(0x5a1d1d), 0);
    lv_obj_align(cn, LV_ALIGN_TOP_MID, 88, 270);
    lv_obj_add_event_cb(cn, on_tm_cancel, LV_EVENT_CLICKED, NULL);
}

/* ---------- reminders ---------- */

static void open_rem_edit(int slot);
static void on_rem_row(lv_event_t *e) { open_rem_edit((int)(intptr_t)lv_event_get_user_data(e)); }

static void fill_reminders(void)
{
    lv_obj_clean(s_rl_list);
    tk_reminder_t *r = tk_reminders();
    // show in time order
    int idx[TK_MAX_REMINDERS], n = 0;
    for (int i = 0; i < TK_MAX_REMINDERS; i++) if (r[i].used) idx[n++] = i;
    for (int a = 0; a < n; a++)
        for (int b = a + 1; b < n; b++)
            if (r[idx[b]].when < r[idx[a]].when) { int t = idx[a]; idx[a] = idx[b]; idx[b] = t; }
    for (int k = 0; k < n; k++) {
        int i = idx[k];
        lv_obj_t *c = card(s_rl_list);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, on_rem_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        time_t w = (time_t)r[i].when;
        struct tm t;
        localtime_r(&w, &t);
        char when[40];
        strftime(when, sizeof(when), "%a %d.%m.%Y  %H:%M", &t);
        lv_obj_t *l1 = lv_label_create(c);
        lv_label_set_text_fmt(l1, "%s%s", r[i].done ? LV_SYMBOL_OK " " : "", when);
        lv_obj_t *l2 = small_label(c);
        lv_obj_set_style_text_color(l2, lv_color_hex(r[i].done ? C_DIM : 0xffffff), 0);
        lv_label_set_text(l2, r[i].text[0] ? r[i].text : "(no text)");
        lv_obj_align(l2, LV_ALIGN_TOP_LEFT, 0, 34);
    }
    if (!n) {
        lv_obj_t *l = small_label(s_rl_list);
        lv_label_set_text(l, "No reminders. Tap + to add one.");
    }
}

static void on_rem_add(lv_event_t *e)
{
    (void)e;
    for (int i = 0; i < TK_MAX_REMINDERS; i++) {
        if (!tk_reminders()[i].used) { open_rem_edit(i); return; }
    }
    // full: reuse the oldest finished one
    for (int i = 0; i < TK_MAX_REMINDERS; i++) {
        if (tk_reminders()[i].done) { open_rem_edit(i); return; }
    }
}

static void open_reminders(void)
{
    fill_reminders();
    go(s_rl, true);
}

static void build_reminders(void)
{
    s_rl = new_screen();
    lv_obj_remove_flag(s_rl, LV_OBJ_FLAG_SCROLLABLE);
    top_bar(s_rl, "Reminders", on_to_menu, on_rem_add);
    s_rl_list = list_box(s_rl);
}

static void rem_text_button(void)
{
    lv_label_set_text_fmt(lv_obj_get_child(s_re_text, 0), LV_SYMBOL_EDIT "  %s", s_rem_text[0] ? s_rem_text : "Add text");
}

static void open_rem_edit(int slot)
{
    s_edit_rem = slot;
    tk_reminder_t *r = &tk_reminders()[slot];
    time_t w = r->used && !r->done ? (time_t)r->when : time(NULL) + 3600;
    struct tm t;
    localtime_r(&w, &t);
    lv_roller_set_selected(s_re_d, t.tm_mday - 1, LV_ANIM_OFF);
    lv_roller_set_selected(s_re_mo, t.tm_mon, LV_ANIM_OFF);
    int y = t.tm_year + 1900 - YEAR0;
    lv_roller_set_selected(s_re_y, y < 0 ? 0 : y >= YEARS ? YEARS - 1 : y, LV_ANIM_OFF);
    lv_roller_set_selected(s_re_h, t.tm_hour, LV_ANIM_OFF);
    lv_roller_set_selected(s_re_mi, r->used && !r->done ? t.tm_min : 0, LV_ANIM_OFF);
    strlcpy(s_rem_text, r->used ? r->text : "", sizeof(s_rem_text));
    rem_text_button();
    if (r->used) lv_obj_remove_flag(s_re_del, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_re_del, LV_OBJ_FLAG_HIDDEN);
    go(s_re, true);
}

static void on_re_save(lv_event_t *e)
{
    (void)e;
    struct tm t = {0};
    t.tm_mday = lv_roller_get_selected(s_re_d) + 1;
    t.tm_mon = lv_roller_get_selected(s_re_mo);
    t.tm_year = YEAR0 + lv_roller_get_selected(s_re_y) - 1900;
    t.tm_hour = lv_roller_get_selected(s_re_h);
    t.tm_min = lv_roller_get_selected(s_re_mi);
    t.tm_isdst = -1;
    tk_reminder_t *r = &tk_reminders()[s_edit_rem];
    r->used = true;
    r->done = false;
    r->when = mktime(&t);
    strlcpy(r->text, s_rem_text, sizeof(r->text));
    tk_reminders_save();
    fill_reminders();
    go(s_rl, false);
}

static void on_re_delete(lv_event_t *e)
{
    (void)e;
    memset(&tk_reminders()[s_edit_rem], 0, sizeof(tk_reminder_t));
    tk_reminders_save();
    fill_reminders();
    go(s_rl, false);
}

static void on_re_back(lv_event_t *e) { (void)e; go(s_rl, false); }
static void on_re_text(lv_event_t *e)
{
    (void)e;
    lv_textarea_set_text(s_tx_ta, s_rem_text);
    go(s_tx, true);
}

static void build_rem_edit(void)
{
    s_re = new_screen();
    lv_obj_remove_flag(s_re, LV_OBJ_FLAG_SCROLLABLE);
    top_bar(s_re, "Reminder", on_re_back, NULL);
    static char months[80];
    int n = 0;
    for (int i = 0; i < 12; i++) n += snprintf(months + n, sizeof(months) - n, "%s%s", MONTHS[i], i < 11 ? "\n" : "");
    static char years[40];
    n = 0;
    for (int i = 0; i < YEARS; i++) n += snprintf(years + n, sizeof(years) - n, "%d%s", YEAR0 + i, i < YEARS - 1 ? "\n" : "");
    s_re_d = roller(s_re, num_opts(1, 31), 92);
    s_re_mo = roller(s_re, months, 110);
    s_re_y = roller(s_re, years, 120);
    lv_roller_set_options(s_re_y, years, LV_ROLLER_MODE_NORMAL);
    lv_obj_align(s_re_d, LV_ALIGN_TOP_MID, -122, 86);
    lv_obj_align(s_re_mo, LV_ALIGN_TOP_MID, -10, 86);
    lv_obj_align(s_re_y, LV_ALIGN_TOP_MID, 120, 86);
    s_re_h = roller(s_re, num_opts(0, 23), 110);
    s_re_mi = roller(s_re, num_opts(0, 59), 110);
    lv_obj_align(s_re_h, LV_ALIGN_TOP_MID, -64, 214);
    lv_obj_align(s_re_mi, LV_ALIGN_TOP_MID, 64, 214);
    lv_obj_t *colon = lv_label_create(s_re);
    lv_label_set_text(colon, ":");
    lv_obj_set_style_text_font(colon, glass_font(26), 0);
    lv_obj_align(colon, LV_ALIGN_TOP_MID, 0, 254);
    s_re_text = pill_button(s_re, "Add text", 360, 50);
    lv_obj_align(s_re_text, LV_ALIGN_TOP_MID, 0, 340);
    lv_obj_add_event_cb(s_re_text, on_re_text, LV_EVENT_CLICKED, NULL);
    lv_label_set_long_mode(lv_obj_get_child(s_re_text, 0), LV_LABEL_LONG_DOT);
    lv_obj_set_width(lv_obj_get_child(s_re_text, 0), 320);
    s_re_del = pill_button(s_re, LV_SYMBOL_TRASH "  Delete", 160, 54);
    lv_obj_set_style_bg_color(s_re_del, lv_color_hex(0x5a1d1d), 0);
    lv_obj_align(s_re_del, LV_ALIGN_BOTTOM_MID, -84, -54);
    lv_obj_add_event_cb(s_re_del, on_re_delete, LV_EVENT_CLICKED, NULL);
    lv_obj_t *sv = pill_button(s_re, LV_SYMBOL_OK "  Save", 160, 54);
    lv_obj_set_style_bg_color(sv, lv_color_hex(C_ACCENT), 0);
    lv_obj_align(sv, LV_ALIGN_BOTTOM_MID, 84, -54);
    lv_obj_add_event_cb(sv, on_re_save, LV_EVENT_CLICKED, NULL);
}

static void on_tx_kb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY) {
        strlcpy(s_rem_text, lv_textarea_get_text(s_tx_ta), sizeof(s_rem_text));
        rem_text_button();
    }
    go(s_re, false);
}

static void build_text(void)
{
    s_tx = new_screen();
    lv_obj_remove_flag(s_tx, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *t = lv_label_create(s_tx);
    lv_label_set_text(t, "Reminder text");
    lv_obj_set_style_text_font(t, glass_font(24), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 30);
    s_tx_ta = lv_textarea_create(s_tx);
    lv_textarea_set_one_line(s_tx_ta, true);
    lv_textarea_set_max_length(s_tx_ta, TK_TEXT_MAX - 1);
    lv_obj_set_width(s_tx_ta, 360);
    lv_obj_align(s_tx_ta, LV_ALIGN_TOP_MID, 0, 72);
    lv_obj_t *kb = lv_keyboard_create(s_tx);
    lv_obj_set_size(kb, 410, 300);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, s_tx_ta);
    lv_obj_add_event_cb(kb, on_tx_kb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(kb, on_tx_kb, LV_EVENT_CANCEL, NULL);
}

/* ---------- ringing ---------- */

static void ring_end(bool snooze)
{
    alert_stop();
    tk_event_done(s_ring_ev, snooze);
    s_ringing = false;
    go(s_ring_return ? s_ring_return : s_menu, false);
}

static void on_dismiss(lv_event_t *e) { (void)e; ring_end(false); }
static void on_snooze(lv_event_t *e) { (void)e; ring_end(true); }

static void ring(tk_event_t ev)
{
    s_ring_ev = ev;
    s_ringing = true;
    lv_obj_t *act = lv_screen_active();
    s_ring_return = act == s_ring ? NULL : act;
    time_t w = (time_t)ev.when;
    struct tm t;
    localtime_r(&w, &t);
    bool alarm = ev.kind == TK_EV_ALARM || ev.kind == TK_EV_SNOOZE;
    switch (ev.kind) {
    case TK_EV_TIMER:
        lv_label_set_text(s_ring_title, LV_SYMBOL_LOOP "\nTimer done");
        lv_label_set_text(s_ring_sub, "");
        break;
    case TK_EV_REMINDER:
        lv_label_set_text_fmt(s_ring_title, LV_SYMBOL_LIST "\n%02d:%02d", t.tm_hour, t.tm_min);
        lv_label_set_text(s_ring_sub, ev.index >= 0 ? tk_reminders()[ev.index].text : "");
        break;
    default:
        lv_label_set_text_fmt(s_ring_title, LV_SYMBOL_BELL "\n%02d:%02d", t.tm_hour, t.tm_min);
        lv_label_set_text(s_ring_sub, ev.kind == TK_EV_SNOOZE ? "Alarm (snoozed)" : "Alarm");
        break;
    }
    if (alarm) lv_obj_remove_flag(s_ring_snooze, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_ring_snooze, LV_OBJ_FLAG_HIDDEN);
    ui_screen_on();
    lv_screen_load(s_ring);
    alert_start();
}

static void build_ring(void)
{
    s_ring = new_screen();
    lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_SCROLLABLE);
    s_ring_title = lv_label_create(s_ring);
    lv_obj_set_style_text_font(s_ring_title, glass_font(48), 0);
    lv_obj_set_style_text_align(s_ring_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_ring_title, lv_color_hex(C_WARN), 0);
    lv_obj_align(s_ring_title, LV_ALIGN_TOP_MID, 0, 60);
    s_ring_sub = lv_label_create(s_ring);
    lv_obj_set_width(s_ring_sub, 360);
    lv_label_set_long_mode(s_ring_sub, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_ring_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_ring_sub, glass_font(26), 0);
    lv_obj_align(s_ring_sub, LV_ALIGN_TOP_MID, 0, 220);
    s_ring_snooze = pill_button(s_ring, "Snooze 5 min", 320, 64);
    lv_obj_align(s_ring_snooze, LV_ALIGN_BOTTOM_MID, 0, -128);
    lv_obj_add_event_cb(s_ring_snooze, on_snooze, LV_EVENT_CLICKED, NULL);
    lv_obj_t *d = pill_button(s_ring, "Dismiss", 320, 64);
    lv_obj_set_style_bg_color(d, lv_color_hex(C_ACCENT), 0);
    lv_obj_align(d, LV_ALIGN_BOTTOM_MID, 0, -50);
    lv_obj_add_event_cb(d, on_dismiss, LV_EVENT_CLICKED, NULL);
}

/* ---------- public ---------- */

static void on_face(lv_event_t *e)
{
    (void)e;
    // the watch face is the desktop's "back" target: reuse its navigation
    ui_go_face();
}

void ui_time_build(void)
{
    build_menu();
    build_alarms();
    build_alarm_edit();
    build_sw();
    build_timer();
    build_reminders();
    build_rem_edit();
    build_text();
    build_ring();
    swipe_back(s_al, s_menu);
    swipe_back(s_sw, s_menu);
    swipe_back(s_tm, s_menu);
    swipe_back(s_rl, s_menu);
}

void ui_time_open(void)
{
    refresh_menu();
    go(s_menu, true);
}

bool ui_time_ringing(void) { return s_ringing; }

int64_t ui_time_next_event_in(void)
{
    int64_t now = time(NULL);
    tk_event_t ev = tk_next_event(now);
    if (ev.kind == TK_EV_NONE) return -1;
    return ev.when > now ? ev.when - now : 0;
}

void ui_time_next_alarm_text(char *out, int len)
{
    int64_t now = time(NULL), best = 0;
    for (int i = 0; i < TK_MAX_ALARMS; i++) {
        int64_t w = tk_alarm_next(&tk_alarms()[i], now);
        if (w && (!best || w < best)) best = w;
    }
    if (!best) { out[0] = 0; return; }
    time_t b = (time_t)best;
    struct tm t;
    localtime_r(&b, &t);
    int days = (int)((best - now) / 86400);
    if (days >= 1) strftime(out, len, "%a %H:%M", &t);
    else snprintf(out, len, "%02d:%02d", t.tm_hour, t.tm_min);
}

void ui_time_tick(lv_obj_t *act)
{
    static uint32_t n;
    n++;
    int64_t now = time(NULL);

    if (!s_ringing && n % 5 == 0) {  // ~1 s: anything due?
        tk_event_t ev = tk_next_event(now);
        if (ev.kind != TK_EV_NONE && ev.when <= now) ring(ev);
    }
    if (s_ringing && !alert_active()) {
        // rang for ALERT_MAX_S without an answer: alarms snooze, the rest is dismissed
        ring_end(s_ring_ev.kind == TK_EV_ALARM || s_ring_ev.kind == TK_EV_SNOOZE);
    }

    if (act == s_menu) {
        menu_clock();
    } else if (act == s_sw) {
        char t[24];
        fmt_sw(tk_sw_elapsed_ms(), t, sizeof(t));
        lv_label_set_text(s_sw_time, t);
    } else if (act == s_tm && tk_timer_left(now) >= 0) {
        char t[24];
        int32_t left = tk_timer_left(now);
        fmt_hms(left, t, sizeof(t));
        lv_label_set_text(s_tm_left, t);
        uint32_t tot = tk_timer_total();
        lv_arc_set_value(s_tm_arc, tot ? (int32_t)(1000LL * left / tot) : 0);
        lv_obj_align_to(s_tm_left, s_tm_arc, LV_ALIGN_CENTER, 0, 0);
    } else if (act == s_tm && !lv_obj_has_flag(s_tm_run, LV_OBJ_FLAG_HIDDEN)) {
        timer_view();  // finished while showing
    }
}
