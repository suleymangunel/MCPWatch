// Watch face in the style of a RoboCop "prime directives" screen (user's design), now on dark
// smoked glass with glass-blue bold monospaced text, corner marks; typed out with an underscore cursor after
// every wake-up. Everything is text with real data: time, date, battery, Wi-Fi
// and MCP state (states that are "in progress" blink, like the old signs did).
// A tap goes to the desktop (handled by the face screen).
#include "esp_attr.h"
#include "directives_face.h"
#include "ui.h"
#include "glass_theme.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "ble.h"
#include "buddy.h"
#include "cli_status.h"
#include "file_server.h"
#include "mcp_server.h"
#include "power.h"
#include "queue_client.h"
#include "settings.h"
#include "ui_ask.h"
#include "ui_walkie.h"
#include "wifi_mgr.h"

// dark smoked glass with backlit liquid-crystal green text; MCP logo under the glass
#define C_BG       0x0e1822   // smoked glass: dark blue-black
#define C_BG_LOW   0x0b131b
#define C_TEXT     0x9fdcff   // glass blue
#define C_SHADOW   0x3d6f8f   // text shadow: a few tones darker than C_TEXT
#define C_MARK     0x3a7aa8
#define C_LOGO     0x123048   // things under the glass: dim blue

#define X0         26        // left margin
#define HEAD_Y     44
#define RULE_Y     92
#define LINE_Y0    116
#define LINE_DY    38
#define N_LINES    9         // header + 8
#define CHAR_MS    25
#define LINE_PAUSE 6         // ticks between lines
#define REFRESH_MS 250       // after typing: values and blinking states


static lv_obj_t *s_panel, *s_rule, *s_cursor;
static lv_obj_t *s_txt[N_LINES], *s_shd[N_LINES];   // line names (and the header): Ghibli font
static lv_obj_t *s_val[N_LINES], *s_vsh[N_LINES];   // values: monospaced, in one column
static lv_font_t *s_f_head, *s_f_name, *s_f_line;
static EXT_RAM_BSS_ATTR char s_vtext[N_LINES][32];
static int s_val_x = 200, s_val_dy;                  // value column, baseline match
// fixed text of each line; the value after it is filled in only once the
// label has been typed (and that line's job has started)
static const char *const LABEL[N_LINES] = {"STATION LOG", "1:TIME", "2:DATE", "3:BATTERY", "4:FILE SRV",
                                           "5:BT", "6:WALKIE", "7:WIFI", "8:MCP SRV"};
#define LINE_WIFI 7   // typing this line starts Wi-Fi
#define LINE_MCP  8   // typing this line starts the message check
static int s_line, s_chars, s_pause;      // typing position
static bool s_typing;
static lv_timer_t *s_timer;
#define LINE_BATT 3
static lv_obj_t *s_plug, *s_plug_sh;  // sign after the battery value: plug (charging off) / heart (limit)
static const lv_image_dsc_t *s_sign;   // NULL = none

// blink: "in progress" states disappear every other half second
static void make_lines(bool blink_off)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);

    power_status_t p = {0};
    char batt[20] = "--";
    if (power_read(&p) == ESP_OK && p.battery_present) {
        // lightning while on USB: charging, or full (the PMU then reports "not charging")
        // lightning only while really charging; on USB without charging say why
        int mode = power_get_charge_mode();  // 0 normal, 1 limit, 2 off (kept in memory: no NVS read 4x/s)
        // the PMIC says "charging" for a moment on plug-in even above the limit:
        // count it only while the battery is really below the stop voltage
        if (p.charging && p.charge_target_mv && p.battery_mv + 30 >= p.charge_target_mv) p.charging = false;
        // the charger stopped (Normal mode) but the number shown still climbs to 100 (1 point per 30 s): keep the
        // lightning until it gets there - "79% FULL" read as a contradiction (2026-12-10, the user's finding)
        bool climbing = !p.charging && p.usb_present && mode == 0 && p.percent < 100;
        const char *tag = (p.charging || climbing) ? " " LV_SYMBOL_CHARGE
                          : !p.usb_present ? ""
                          : mode == 2 ? ""        // plug sign drawn after the text (place_plug)
                          : mode == 1 ? ""        // heart (battery health) drawn after the text
                          : " FULL";
        extern const lv_image_dsc_t plug_icon, health_icon;
        s_sign = (p.charging || climbing || !p.usb_present) ? NULL : mode == 2 ? &plug_icon : mode == 1 ? &health_icon : NULL;
        snprintf(batt, sizeof(batt), "%d%%%s", p.percent, tag);
    } else if (p.usb_present) {
        snprintf(batt, sizeof(batt), "USB");
    }

    wifi_mgr_status_t w;
    wifi_mgr_get_status(&w);
    bool online = w.state == WIFI_MGR_CONNECTED;
    const char *wifi;
    switch (w.state) {
    case WIFI_MGR_CONNECTED: wifi = "ONLINE"; break;
    case WIFI_MGR_CONNECTING: wifi = blink_off ? "" : "CONNECTING"; break;
    case WIFI_MGR_FAILED: wifi = "FAILED"; break;
    case WIFI_MGR_IDLE: wifi = "NO NETWORK"; break;
    default: wifi = "OFF"; break;
    }

    // MCP: off / standby (no Wi-Fi yet) / checking (blinks) / awaiting reply / online
    const char *mcp;
    if (!mcp_enabled() && !queue_enabled()) mcp = "OFFLINE";
    else if (ui_ask_active()) mcp = "AWAIT REPLY";
    else if (queue_replied()) mcp = "REPLY SENT";
    else if (online && queue_checking()) mcp = blink_off ? "" : "CHECKING";
    else if (online && cli_waiting()) mcp = blink_off ? "" : "WAITING";  // Claude Code waits for you
    else if (online && cli_working()) mcp = blink_off ? "" : "WORKING";  // Claude Code is at work
    else if (online) mcp = "ACTIVE";
    else mcp = "STANDBY";

    const char *fsrv = !file_server_files_on() ? "OFF"
                       : file_server_transferring() ? (blink_off ? "" : "TRANSFERRING")
                       : "ON";
    char wbuf[16];
    const char *walk = ui_walkie_state(wbuf, sizeof(wbuf));
    // BT: Bluetooth and the Claude Desktop (Hardware Buddy) session behind it
    const char *bt = !ble_is_enabled()        ? "OFF"
                     : !ble_connected()       ? "ON"
                     : !ble_encrypted()       ? "PAIRING"
                     : buddy_prompt_waiting() ? (blink_off ? "" : "APPROVE")
                     : buddy_session_running() ? (blink_off ? "" : "WORKING")
                     : buddy_linked()         ? "DESKTOP"
                                              : "ON";
    const char *val[N_LINES] = {"", NULL, NULL, batt, fsrv, bt, walk, wifi, mcp};
    char tbuf[24], dbuf[40];  // room for any int: the compiler cannot bound the fields
    snprintf(tbuf, sizeof(tbuf), "%02d:%02d", tm.tm_hour, tm.tm_min);
    snprintf(dbuf, sizeof(dbuf), "%02d.%02d.%04d", tm.tm_mday, tm.tm_mon + 1, tm.tm_year + 1900);
    val[1] = tbuf;
    val[2] = dbuf;
    for (int i = 0; i < N_LINES; i++) snprintf(s_vtext[i], sizeof(s_vtext[i]), "%s", val[i]);
}

static int line_y(int i) { return i == 0 ? HEAD_Y : LINE_Y0 + (i - 1) * LINE_DY; }
static int s_head_x = X0;                // header is centred on the screen
static int line_x(int i) { return i == 0 ? s_head_x : X0; }

static const lv_font_t *name_font(int i) { return i == 0 ? s_f_head : s_f_name; }
static int name_ls(int i) { return i == 0 ? 2 : 1; }

// width of the first n characters of a line name (proportional font)
static int prefix_w(int i, int n)
{
    char buf[40];
    memcpy(buf, LABEL[i], n);
    buf[n] = 0;
    lv_point_t sz;
    lv_text_get_size(&sz, buf, name_font(i), name_ls(i), 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return sz.x;
}

static void place_plug(void)
{
    bool line_done = !s_typing || s_line > LINE_BATT;
    if (!s_plug || !s_sign || !line_done) {
        if (s_plug) {
            lv_obj_add_flag(s_plug, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_plug_sh, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    lv_point_t pt;
    lv_label_get_letter_pos(s_val[LINE_BATT], strlen(lv_label_get_text(s_val[LINE_BATT])), &pt);
    int x = s_val_x + pt.x + 6, y = line_y(LINE_BATT) + s_val_dy + (lv_font_get_line_height(s_f_line) - 22) / 2;
    if (lv_image_get_src(s_plug) != s_sign) {
        lv_image_set_src(s_plug, s_sign);
        lv_image_set_src(s_plug_sh, s_sign);
    }
    lv_obj_set_pos(s_plug, x, y);
    lv_obj_set_pos(s_plug_sh, x + 3, y + 4);
    lv_obj_remove_flag(s_plug, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_plug_sh, LV_OBJ_FLAG_HIDDEN);
}

static void set_name(int i, const char *text)
{
    if (!strcmp(lv_label_get_text(s_txt[i]), text)) return;
    lv_label_set_text(s_txt[i], text);
    lv_label_set_text(s_shd[i], text);
}

static void set_val(int i, const char *text)
{
    if (!s_val[i] || !strcmp(lv_label_get_text(s_val[i]), text)) return;
    lv_label_set_text(s_val[i], text);
    lv_label_set_text(s_vsh[i], text);
}

// underscore cursor, on the baseline of the character cell
static void place_cursor(int i, int n)
{
    const lv_font_t *f = name_font(i);
    int base = lv_font_get_line_height(f) - f->base_line;
    lv_obj_set_size(s_cursor, lv_font_get_glyph_width(f, 'N', 0), 4);
    lv_obj_set_pos(s_cursor, line_x(i) + prefix_w(i, n) + (n ? name_ls(i) : 0), line_y(i) + base + 2);
}

static void tick(lv_timer_t *t)
{
    if (!s_typing) {
        if (ui_screen_is_off()) return;  // dark screen: nothing to show (refreshed again when it lights up)
        bool blink_off = (lv_tick_get() / 500) % 2;
        make_lines(blink_off);
        for (int i = 1; i < N_LINES; i++) set_val(i, s_vtext[i]);
        place_plug();
        return;
    }
    // lines already typed stay live (Wi-Fi / MCP state changes during the typing)
    static uint32_t last_live;
    if (lv_tick_get() - last_live >= REFRESH_MS) {
        last_live = lv_tick_get();
        bool blink_off = (lv_tick_get() / 500) % 2;
        make_lines(blink_off);
        for (int i = 1; i < s_line; i++) set_val(i, s_vtext[i]);  // finished lines only
        place_plug();
    }
    if (s_pause > 0) {
        s_pause--;
        return;
    }
    int len = strlen(LABEL[s_line]);
    if (s_chars < len) {  // type the fixed text
        s_chars++;
        char buf[40];
        memcpy(buf, LABEL[s_line], s_chars);
        buf[s_chars] = 0;
        set_name(s_line, buf);
        place_cursor(s_line, s_chars);
        return;
    }
    // label written: now this line's job runs, then its value appears
    if (s_line == LINE_WIFI) queue_gate_wifi();  // Wi-Fi starts only now
    if (s_line == LINE_MCP) queue_gate_mcp();    // the message check starts only now
    if (s_line == 0) lv_obj_remove_flag(s_rule, LV_OBJ_FLAG_HIDDEN);  // rule under the header
    make_lines(false);                     // reads time / date / battery / states
    if (s_line > 0) set_val(s_line, s_vtext[s_line]);
    if (++s_line >= N_LINES) {  // done, like the GIF's last frame: no cursor
        s_typing = false;
        lv_obj_add_flag(s_cursor, LV_OBJ_FLAG_HIDDEN);
        lv_timer_set_period(t, REFRESH_MS);
        return;
    }
    s_chars = 0;
    s_pause = LINE_PAUSE;
    place_cursor(s_line, 0);
}

static lv_obj_t *mark(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_style_bg_color(o, lv_color_hex(C_MARK), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *text_label(lv_obj_t *parent, const lv_font_t *f, int ls, uint32_t col, int x, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_letter_space(l, ls, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_set_pos(l, x, y);
    lv_label_set_text(l, "");
    return l;
}

void dir_frame(lv_obj_t *parent)
{
    // corner marks: quarter circles parallel to the screen's rounded corners.
    // Measured with a ruler screen: the visible corners are circles of ~100 px
    // radius (edges fully visible from 100 px on). Marks: same centre, 14 px in.
    const int W = 410, H = 502, RC = 100, m = 14, R = RC - m, T = 4;
    static const struct { int x, y, a0, a1; } arcs[4] = {
        {0, 0, 180, 270},                  // top left
        {1, 0, 270, 360},                  // top right
        {1, 1, 0, 90},                     // bottom right
        {0, 1, 90, 180},                   // bottom left
    };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *a = lv_arc_create(parent);
        lv_obj_set_size(a, 2 * R, 2 * R);
        lv_obj_set_pos(a, arcs[i].x ? W - RC - R : RC - R, arcs[i].y ? H - RC - R : RC - R);
        lv_arc_set_bg_angles(a, arcs[i].a0, arcs[i].a1);
        lv_obj_set_style_arc_width(a, T, LV_PART_MAIN);
        lv_obj_set_style_arc_color(a, lv_color_hex(C_MARK), LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
        lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
        lv_obj_set_style_pad_all(a, 0, LV_PART_KNOB);
        lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    }

}

void dir_build(lv_obj_t *face)
{
    // the watch's typeface (TeX Gyre Adventor Bold, glass_font); values stay in one column
    s_f_head = (lv_font_t *)glass_font(30);
    s_f_name = (lv_font_t *)glass_font(23);
    s_f_line = (lv_font_t *)glass_font(22);

    s_panel = lv_obj_create(face);
    lv_obj_remove_style_all(s_panel);
    lv_obj_set_size(s_panel, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(s_panel, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);  // taps reach the face

    // background: the bottom layer (ui_init), so it stays still when the face slides
    // the corner arcs are on the bottom layer with the background (dir_frame), so
    // they stay still when the face slides
    const int W = 410;
    s_rule = mark(s_panel, X0, RULE_Y, W - 2 * X0, 2);
    lv_obj_add_flag(s_rule, LV_OBJ_FLAG_HIDDEN);

    s_head_x = (W - prefix_w(0, strlen(LABEL[0]))) / 2;  // centred
    // value column: right of the widest line name; baselines of both fonts aligned
    int widest = 0;
    for (int i = 1; i < N_LINES; i++) {
        int wd = prefix_w(i, strlen(LABEL[i]));
        if (wd > widest) widest = wd;
    }
    s_val_x = X0 + widest + 14;
    s_val_dy = (lv_font_get_line_height(s_f_name) - s_f_name->base_line) -
               (lv_font_get_line_height(s_f_line) - s_f_line->base_line);
    for (int i = 0; i < N_LINES; i++) {
        s_shd[i] = text_label(s_panel, name_font(i), name_ls(i), C_SHADOW, line_x(i) + 3, line_y(i) + 4);
        lv_obj_set_style_text_opa(s_shd[i], LV_OPA_COVER, 0);
        s_txt[i] = text_label(s_panel, name_font(i), name_ls(i), C_TEXT, line_x(i), line_y(i));
        if (i == 0) continue;
        s_vsh[i] = text_label(s_panel, s_f_line, 2, C_SHADOW, s_val_x + 3, line_y(i) + s_val_dy + 4);
        lv_obj_set_style_text_opa(s_vsh[i], LV_OPA_COVER, 0);
        s_val[i] = text_label(s_panel, s_f_line, 2, C_TEXT, s_val_x, line_y(i) + s_val_dy);
    }
    extern const lv_image_dsc_t plug_icon;
    s_plug_sh = lv_image_create(s_panel);
    lv_image_set_src(s_plug_sh, &plug_icon);
    lv_obj_set_style_image_recolor(s_plug_sh, lv_color_hex(C_SHADOW), 0);
    lv_obj_set_style_image_recolor_opa(s_plug_sh, LV_OPA_COVER, 0);
    s_plug = lv_image_create(s_panel);
    lv_image_set_src(s_plug, &plug_icon);
    lv_obj_set_style_image_recolor(s_plug, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_image_recolor_opa(s_plug, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_plug, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_plug_sh, LV_OBJ_FLAG_HIDDEN);
    s_cursor = mark(s_panel, X0, HEAD_Y, 14, 24);
    lv_obj_set_style_bg_color(s_cursor, lv_color_hex(C_TEXT), 0);

    s_timer = lv_timer_create(tick, REFRESH_MS, NULL);
}

void dir_show(void)
{
    if (!s_panel) return;
    for (int i = 0; i < N_LINES; i++) {
        set_name(i, "");
        set_val(i, "");
    }
    lv_obj_add_flag(s_rule, LV_OBJ_FLAG_HIDDEN);
    s_line = 0;
    s_chars = 0;
    s_pause = 8;  // the GIF starts with the bare cursor for a moment
    s_typing = true;
    place_cursor(0, 0);
    lv_obj_remove_flag(s_cursor, LV_OBJ_FLAG_HIDDEN);
    lv_timer_set_period(s_timer, CHAR_MS);
}

bool dir_typing(void) { return s_typing; }
