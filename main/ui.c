// Watch UI: watch face, Info, Settings, Wi-Fi network list, Wi-Fi password.
// Labels are English. One font, TeX Gyre Adventor (with Turkish letters, for messages); Montserrat only as the
// fallback for LVGL's symbols.
#include "esp_log.h"
#include "driver/gpio.h"
#include "storage.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "esp_pm.h"
#include "ui.h"
#include "ui_common.h"
#include "ui_files.h"
#include "ui_walkie.h"
#include "ui_level.h"
#include "ui_time.h"
#include "ui_mcp.h"
#include "ui_charge.h"
#include "ui_sounds.h"
#include "wrist_wake.h"
#include "mcp_server.h"
#include "queue_client.h"
#include "directives_face.h"
#include "glass_theme.h"
#include "tower_anim.h"
#include "ui_ask.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "ble.h"
#include "buddy.h"
#include "clock.h"
#include "esp_err.h"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "lvgl.h"
#include "alert.h"
#include "display.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "power.h"
#include "settings.h"
#include "version.h"
#include "esp_wifi_types.h"
#include "wifi_mgr.h"


static const uint16_t SLEEP_CHOICES[] = {5, 10, 15, 30, 60, 120};
#define SLEEP_OPTIONS "5 s\n10 s\n15 s\n30 s\n60 s\n120 s"

static ui_sleep_cb_t s_sleep_cb;
static const char *s_wake_info;

// screens
static lv_obj_t *s_face, *s_desktop, *s_info, *s_settings, *s_wifi_list, *s_wifi_pass;
// face
// info
static lv_obj_t *s_info_batt, *s_info_fw;
// desktop pages
// settings
static lv_obj_t *s_sw_wifi, *s_wifi_state, *s_btn_connect, *s_sw_bt;
static lv_obj_t *s_slider, *s_slider_val, *s_dd_sleep, *s_dd_wake, *s_up_label;
static lv_obj_t *s_sw_wk_btn, *s_sw_wk_mot, *s_wk_note;
// wifi list / password
static lv_obj_t *s_list, *s_list_state, *s_pass_title, *s_pass_ta, *s_pass_state;
static char s_pass_ssid[33];
static lv_obj_t *s_wifi_return;  // screen that opened the network list
static bool s_scan_pending;

static uint32_t s_tick;
static power_status_t s_pwr;
static bool s_pwr_ok;


/* ---------- helpers ---------- */

lv_obj_t *new_screen(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(scr, lv_color_hex(GL_TEXT), 0);
    lv_obj_set_style_text_font(scr, glass_font(22), 0);
    glass_background(scr);  // smoked glass + dome vignette on every screen
    return scr;
}

void go(lv_obj_t *scr, bool forward)
{
    lv_screen_load_anim(scr, forward ? LV_SCREEN_LOAD_ANIM_MOVE_LEFT : LV_SCREEN_LOAD_ANIM_MOVE_RIGHT,
                        180, 0, false);
}

lv_obj_t *pill_button(lv_obj_t *parent, const char *text, int w, int h)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, h / 2, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(GL_MARK), 0);
    lv_obj_set_style_shadow_width(b, 12, 0);  // the glass theme: buttons cast a soft shadow
    lv_obj_set_style_shadow_offset_x(b, 3, 0);
    lv_obj_set_style_shadow_offset_y(b, 4, 0);
    lv_obj_set_style_shadow_color(b, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(b, 170, 0);
    lv_obj_set_style_text_color(b, lv_color_hex(GL_TEXT), 0);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, glass_font(22), 0);  // LCD mono (symbols from the fallback)
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}

static void on_back_to_face(lv_event_t *e) { (void)e; go(s_face, false); }
static void on_back_from_wifi_list(lv_event_t *e) { (void)e; go(s_wifi_return ? s_wifi_return : s_settings, false); }

// Title bar with a back button; returns a scrollable column below it.
lv_obj_t *page(lv_obj_t *scr, const char *title, lv_event_cb_t back_cb)
{
    lv_obj_t *back = pill_button(scr, LV_SYMBOL_LEFT, 64, 52);
    lv_obj_align(back, LV_ALIGN_TOP_LEFT, 34, 28);
    lv_obj_add_event_cb(back, back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *t = lv_label_create(scr);
    char up[32];  // titles in capitals, LCD mono, with a shadow (like the watch face)
    snprintf(up, sizeof(up), "%s", title);
    for (char *c = up; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
    lv_label_set_text(t, up);
    lv_obj_set_style_text_font(t, glass_font(26), 0);
    lv_obj_set_style_text_letter_space(t, 2, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(GL_TEXT), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 18, 34);
    lv_obj_update_layout(t);
    glass_shadow_label(t);

    lv_obj_t *col = lv_obj_create(scr);
    lv_obj_set_size(col, 380, 392);
    lv_obj_align(col, LV_ALIGN_TOP_MID, 0, 90);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(col, 0, 0);
    lv_obj_set_style_text_color(col, lv_color_hex(GL_TEXT), 0);
    lv_obj_set_style_pad_all(col, 4, 0);
    // after pad_all (which would reset it): the last item (e.g. "Sleep now") stays above the rounded corners
    lv_obj_set_style_pad_bottom(col, 72, 0);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollbar_mode(col, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(col, LV_DIR_VER);
    return col;
}

lv_obj_t *card(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_width(c, LV_PCT(100));
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(c, 210, 0);  // the glass shows a little through
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(GL_MARK), 0);
    lv_obj_set_style_border_opa(c, 160, 0);
    lv_obj_set_style_radius(c, 18, 0);
    lv_obj_set_style_pad_all(c, 14, 0);
    lv_obj_set_style_text_color(c, lv_color_hex(GL_TEXT), 0);
    lv_obj_set_style_pad_row(c, 8, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

// Card with a label on the left and a widget slot on the right.
lv_obj_t *row(lv_obj_t *parent, const char *label)
{
    lv_obj_t *c = card(parent);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *l = lv_label_create(c);
    lv_label_set_text(l, label);
    return c;
}

lv_obj_t *small_label(lv_obj_t *parent)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, glass_font(18), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(C_DIM), 0);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}

/* ---------- watch face ---------- */

// Round app icon with a caption underneath, like a phone home screen.
lv_obj_t *app_icon(lv_obj_t *parent, const char *glyph, uint32_t color,
                          const char *caption, lv_event_cb_t cb)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 120, 130);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *circle = lv_obj_create(box);
    lv_obj_remove_style_all(circle);
    lv_obj_set_size(circle, 92, 92);
    lv_obj_align(circle, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(circle, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(circle, lv_color_hex(color), 0);
    lv_obj_set_style_bg_grad_color(circle, lv_color_darken(lv_color_hex(color), LV_OPA_30), 0);
    lv_obj_set_style_bg_grad_dir(circle, LV_GRAD_DIR_VER, 0);
    lv_obj_remove_flag(circle, LV_OBJ_FLAG_CLICKABLE);
    // pressed feedback on the whole icon
    lv_obj_set_style_transform_scale(box, 236, LV_STATE_PRESSED);
    lv_obj_set_style_transform_pivot_x(box, 60, 0);
    lv_obj_set_style_transform_pivot_y(box, 46, 0);

    lv_obj_t *g = lv_label_create(circle);
    lv_label_set_text(g, glyph);
    lv_obj_set_style_text_font(g, glass_font(48), 0);
    lv_obj_set_style_text_color(g, lv_color_hex(GL_TEXT), 0);
    lv_obj_center(g);

    lv_obj_t *cap = lv_label_create(box);
    lv_label_set_text(cap, caption);
    lv_obj_set_style_text_font(cap, glass_font(18), 0);
    lv_obj_set_style_text_color(cap, lv_color_hex(0xd0d0d0), 0);
    lv_obj_align(cap, LV_ALIGN_BOTTOM_MID, 0, 0);
    return box;
}

static void on_open_desktop(lv_event_t *e) { (void)e; go(s_desktop, true); }
static void on_open_files(lv_event_t *e) { (void)e; ui_files_open(); }
static void on_open_walkie(lv_event_t *e) { (void)e; ui_walkie_open(); }
static void on_open_level(lv_event_t *e) { (void)e; ui_level_open(); }
static void on_open_time(lv_event_t *e) { (void)e; ui_time_open(); }
static void on_open_mcp(lv_event_t *e) { (void)e; ui_mcp_open(); }
static void on_open_buddy(lv_event_t *e) { (void)e; ui_mcp_open_buddy(); }
static void on_open_charge(lv_event_t *e) { (void)e; ui_charge_open(); }
static void on_open_sounds(lv_event_t *e) { (void)e; ui_sounds_open(); }
static void on_dev_mode(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    settings_set_i32("dev_mode", on);
    if (!on) queue_dev_mode_off();  // a timer below 15 min is switched off
}

extern const lv_image_dsc_t mcp_logo;    // mcp_logo.c (A8: drawn in the recolor colour)
extern const lv_image_dsc_t files_icon;     // files_icon.c (ARGB8888, vintage filing cabinet)
extern const lv_image_dsc_t settings_icon;  // settings_icon.c (ARGB8888, spanner and screwdriver)
extern const lv_image_dsc_t time_icon;    // time_icon.c (ARGB8888, classic clock)
extern const lv_image_dsc_t walkie_icon;  // walkie_icon.c (ARGB8888, studio microphone)
extern const lv_image_dsc_t level_icon;  // level_icon.c (ARGB8888, attitude indicator)

// app_icon with an image instead of a font glyph
static lv_obj_t *app_icon_image(lv_obj_t *parent, const lv_image_dsc_t *img, uint32_t bg, uint32_t fg,
                                const char *caption, lv_event_cb_t cb)
{
    lv_obj_t *box = app_icon(parent, "", bg, caption, cb);
    lv_obj_t *circle = lv_obj_get_child(box, 0);
    lv_obj_t *im = lv_image_create(circle);
    lv_image_set_src(im, img);
    lv_obj_set_style_image_recolor(im, lv_color_hex(fg), 0);
    lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(im);
    return box;
}
static void on_back_to_desktop(lv_event_t *e) { (void)e; go(s_desktop, false); }
static void update_info(void);
static void on_open_info(lv_event_t *e) { (void)e; update_info(); go(s_info, true); }
static void sync_controls(void);
static void on_open_settings(lv_event_t *e) { (void)e; sync_controls(); go(s_settings, true); }

static void build_face(void)
{
    // the watch face is the "prime directives" screen (RoboCop style): all text
    s_face = new_screen();
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_delete(lv_obj_get_child(s_face, 0));  // background: the bottom layer (see ui_init)
    lv_obj_set_style_bg_opa(s_face, LV_OPA_TRANSP, 0);
    dir_build(s_face);

    // tap anywhere on the watch face -> desktop
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_face, on_open_desktop, LV_EVENT_CLICKED, NULL);
}

/* ---------- desktop: 3 x 3 icon grid ---------- */
// Screen 410 x 502 with rounded corners; 20 px side / 30 px top-bottom margin
// -> cells of 123 x 147 px. Icon = 92 px circle + caption (box 120 x 130).
#define GRID_COLS    3
#define GRID_ROWS    3
#define GRID_MARGIN_X 20
#define GRID_MARGIN_Y 30
#define CELL_W ((BSP_LCD_H_RES - 2 * GRID_MARGIN_X) / GRID_COLS)   // 123
#define CELL_H ((BSP_LCD_V_RES - 2 * GRID_MARGIN_Y) / GRID_ROWS)   // 147

static void place_in_grid(lv_obj_t *icon, int index)
{
    int col = index % GRID_COLS, row = index / GRID_COLS;
    int x = GRID_MARGIN_X + col * CELL_W + (CELL_W - 120) / 2;
    int y = GRID_MARGIN_Y + row * CELL_H + (CELL_H - 130) / 2;
    lv_obj_set_pos(icon, x, y);
}

// Desktop icons in their natural colours (after glass_icon): glyph colour (-1 = keep,
// -2 = full-colour image, no recolor), circle colour (-1 = keep glass), shadow on/off.
static void icon_natural(lv_obj_t *box, int32_t glyph, int32_t circle_col, bool shadow)
{
    lv_obj_t *circle = lv_obj_get_child(box, 0);
    if (circle_col >= 0) {  // a solid circle (MCP: its original white)
        lv_obj_set_style_bg_color(circle, lv_color_hex(circle_col), 0);
        lv_obj_set_style_bg_opa(circle, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_main_opa(circle, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_grad_opa(circle, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_grad_dir(circle, LV_GRAD_DIR_NONE, 0);
    }
    lv_color_t shc = lv_color_hex(GL_SHADOW);
    uint32_t n = lv_obj_get_child_count(circle);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_get_child(circle, i);
        bool is_label = lv_obj_check_type(c, &lv_label_class);
        if (is_label && !lv_label_get_text(c)[0]) continue;
        bool is_shadow = is_label ? lv_color_eq(lv_obj_get_style_text_color(c, 0), shc)
                                  : lv_color_eq(lv_obj_get_style_image_recolor(c, 0), shc);
        if (is_shadow) {
            if (!shadow) {
                lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
            } else if (is_label) {
                lv_obj_set_style_text_color(c, lv_color_black(), 0);
                lv_obj_set_style_text_opa(c, LV_OPA_60, 0);
            } else {
                lv_obj_set_style_image_recolor(c, lv_color_black(), 0);
                lv_obj_set_style_image_opa(c, LV_OPA_60, 0);
            }
        } else if (glyph == -2) {
            lv_obj_set_style_image_recolor_opa(c, LV_OPA_TRANSP, 0);  // its own colours
        } else if (glyph >= 0) {
            if (is_label) lv_obj_set_style_text_color(c, lv_color_hex(glyph), 0);
            else lv_obj_set_style_image_recolor(c, lv_color_hex(glyph), 0);
        }
    }
}

// "Clawd", the pixel character Claude Code shows at start-up, drawn from rectangles
// (crisp at any size). Terminal cells are 1:2, so one unit is 4 x 8 px: body 14 x 4
// units, arms beside row 1, eyes in columns 3 and 10, four legs below.
static void clawd(lv_obj_t *circle)
{
    static const struct { uint8_t x, y, w, h; bool eye; } R[] = {
        {4, 0, 56, 32, false},                         // body
        {0, 8, 4, 8, false},   {60, 8, 4, 8, false},   // arms
        {16, 8, 4, 8, true},   {44, 8, 4, 8, true},    // eyes
        {4, 34, 4, 6, false},  {12, 34, 4, 6, false},  // legs
        {48, 34, 4, 6, false}, {56, 34, 4, 6, false},
    };
    lv_obj_t *box = lv_obj_create(circle);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 64, 40);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(box);
    for (size_t i = 0; i < sizeof(R) / sizeof(R[0]); i++) {
        lv_obj_t *r = lv_obj_create(box);
        lv_obj_remove_style_all(r);
        lv_obj_set_pos(r, R[i].x, R[i].y);
        lv_obj_set_size(r, R[i].w, R[i].h);
        lv_obj_set_style_bg_color(r, lv_color_hex(R[i].eye ? 0x000000 : 0xd97757), 0);  // Claude orange
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
    }
}

static void build_desktop(void)
{
    s_desktop = new_screen();
    lv_obj_remove_flag(s_desktop, LV_OBJ_FLAG_SCROLLABLE);
    // transparent: the blueprint background lives on the bottom layer and stays
    // still while the face / desktop slide over it
    lv_obj_delete(lv_obj_get_child(s_desktop, 0));
    lv_obj_set_style_bg_opa(s_desktop, LV_OPA_TRANSP, 0);
    lv_obj_t *icons[] = {
        app_icon_image(s_desktop, &time_icon, 0, 0, "Time", on_open_time),  // classic analog clock
        app_icon(s_desktop, "i", 0, "Info", on_open_info),
        app_icon_image(s_desktop, &settings_icon, 0, 0, "Settings", on_open_settings),  // spanner + screwdriver
        app_icon_image(s_desktop, &files_icon, 0, 0, "Files", on_open_files),  // filing cabinet
        app_icon_image(s_desktop, &walkie_icon, 0, 0, "Walkie", on_open_walkie),  // capsule studio mic
        app_icon_image(s_desktop, &level_icon, 0, 0, "Level", on_open_level),  // attitude indicator
        app_icon_image(s_desktop, &mcp_logo, 0, 0, "MCP", on_open_mcp),
        app_icon(s_desktop, "", 0, "Buddy", on_open_buddy),  // Claude Desktop (Bluetooth): Clawd, drawn below
    };
    for (int i = 0; i < (int)(sizeof(icons) / sizeof(icons[0])); i++) {
        place_in_grid(icons[i], i);
        glass_icon(icons[i]);  // dark glass circle, blue ring, glass caption
    }
    // natural colours: clock, microphone, horizon and tools are full-colour images;
    // the info "i" in info blue, the folder full colour, MCP in its original
    // black-on-white
    icon_natural(icons[0], -2, -1, true);        // Time
    icon_natural(icons[1], 0x0a84ff, -1, true);  // Info
    icon_natural(icons[2], -2, -1, true);        // Settings
    icon_natural(icons[3], -2, -1, true);        // Files
    icon_natural(icons[4], -2, -1, true);        // Walkie
    icon_natural(icons[5], -2, -1, true);        // Level
    icon_natural(icons[6], 0x000000, 0xf2f2f7, false);  // MCP
    clawd(lv_obj_get_child(icons[7], 0));  // Buddy: the Claude Code pixel character
    // cell 8 free for a future app

    // tap on an empty spot -> back to the clock (icons do not bubble their clicks)
    lv_obj_add_flag(s_desktop, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_desktop, on_back_to_face, LV_EVENT_CLICKED, NULL);
}

/* ---------- info ---------- */

static void build_info(void)
{
    s_info = new_screen();
    lv_obj_t *col = page(s_info, "Info", on_back_to_desktop);

    lv_obj_t *c = card(col);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *h = lv_label_create(c);
    lv_label_set_text(h, LV_SYMBOL_BATTERY_FULL "  Battery");
    s_info_batt = small_label(c);
    lv_obj_set_style_text_color(s_info_batt, lv_color_hex(GL_TEXT), 0);

    c = card(col);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    h = lv_label_create(c);
    lv_label_set_text(h, LV_SYMBOL_FILE "  Firmware");
    s_info_fw = small_label(c);
    lv_obj_set_style_text_color(s_info_fw, lv_color_hex(GL_TEXT), 0);

    const esp_app_desc_t *app = esp_app_get_description();
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    lv_label_set_text_fmt(s_info_fw,
                          "Version:  %s\n"
                          "Built:  %s %s\n"
                          "ESP-IDF:  %s\n"
                          "Chip:  ESP32-S3 rev %d.%d, %d cores\n"
                          "MAC:  %02X:%02X:%02X:%02X:%02X:%02X\n"
                          "%s",
                          FW_VERSION, app->date, app->time, app->idf_ver,
                          chip.revision / 100, chip.revision % 100, chip.cores, mac[0], mac[1],
                          mac[2], mac[3], mac[4], mac[5], s_wake_info);
}

static void battery_details(char *out, size_t len)
{
    if (!s_pwr_ok) {
        snprintf(out, len, "Power chip (AXP2101) not found");
        return;
    }
    const power_status_t *p = &s_pwr;
    char batt[64];
    if (p->battery_present) {
        snprintf(batt, sizeof(batt), "%d %%  (%u mV)", p->percent, p->battery_mv);
    } else {
        snprintf(batt, sizeof(batt), "not connected");
    }
    char usb[40];
    if (p->usb_present) {
        snprintf(usb, sizeof(usb), "connected (%u mV)", p->usb_mv);
    } else {
        snprintf(usb, sizeof(usb), "not connected");
    }
    const char *state = !p->battery_present ? "-"
                       : p->charging        ? "Charging"
                       : p->stage == POWER_CHG_DONE ? "Full"
                       : p->usb_present     ? "On USB power"
                                            : "Discharging";
    snprintf(out, len,
             "Level:  %s\n"
             "State:  %s\n"
             "Charger:  %s\n"
             "USB:  %s\n"
             "System:  %u mV\n"
             "Power chip temp:  %.1f C",
             batt, state, power_stage_str(p->stage), usb, p->system_mv, (double)p->pmu_temp_c);
}

static void update_info(void)
{
    char buf[256];
    battery_details(buf, sizeof(buf));
    lv_label_set_text(s_info_batt, buf);
}

/* ---------- settings ---------- */

static void on_wifi_switch(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    settings_set_wifi(on);
    if (!on) mcp_set_enabled(false);  // the MCP server cannot run without Wi-Fi
    wifi_mgr_set_enabled(on);
}

static void set_checked(lv_obj_t *o, bool on)
{
    if (on) lv_obj_add_state(o, LV_STATE_CHECKED);
    else lv_obj_remove_state(o, LV_STATE_CHECKED);
}

// Settings and the desktop pages have their own widgets: copy the saved state in.
static void sync_controls(void)
{
    set_checked(s_sw_wifi, wifi_mgr_is_enabled());  // real state (message check may switch it on)
    int b = settings_get_brightness();
    lv_slider_set_value(s_slider, b, LV_ANIM_OFF);
    lv_label_set_text_fmt(s_slider_val, "%d %%", b);
}

static void on_bt_switch(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    settings_set_bt(on);
    ble_set_enabled(on);
}

// the "50%" button left of the brightness slider sets 50 % at once (the user's wish, 2026-12-11)
static void on_brightness_half(lv_event_t *e)
{
    (void)e;
    lv_slider_set_value(s_slider, 50, LV_ANIM_ON);
    lv_label_set_text(s_slider_val, "50 %");
    bsp_display_brightness_set(50);
    settings_set_brightness(50);
}

static void on_slider(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target_obj(e);
    int v = lv_slider_get_value(sl);
    lv_label_set_text_fmt(s_slider_val, "%d %%", v);
    bsp_display_brightness_set(v);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) {
        settings_set_brightness((uint8_t)v);
    }
}

static void on_sleep_dd(lv_event_t *e)
{
    (void)e;
    settings_set_sleep_s(SLEEP_CHOICES[lv_dropdown_get_selected(s_dd_sleep)]);
}

static void on_wake_dd(lv_event_t *e)
{
    (void)e;
    settings_set_gesture(lv_dropdown_get_selected(s_dd_wake) == 0 ? WRIST_GESTURE_RAISE
                                                                  : WRIST_GESTURE_DOUBLE_SHAKE);
}

// Wake-up sources: BOOT button and/or movement; one of them always stays on
static void on_wake_src(lv_event_t *e)
{
    bool btn = lv_obj_has_state(s_sw_wk_btn, LV_STATE_CHECKED);
    bool mot = lv_obj_has_state(s_sw_wk_mot, LV_STATE_CHECKED);
    if (!btn && !mot) {
        lv_obj_add_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);  // undo: no way to wake otherwise
        lv_label_set_text(s_wk_note, "One of them must stay on, or the watch could not wake up.");
        return;
    }
    lv_label_set_text(s_wk_note, "");
    settings_set_i32("wk_btn", btn);
    settings_set_i32("wk_mot", mot);
    wrist_wake_set_sources(btn, mot);
    if (mot) lv_obj_remove_state(s_dd_wake, LV_STATE_DISABLED);
    else lv_obj_add_state(s_dd_wake, LV_STATE_DISABLED);
}

static void on_tz_dd(lv_event_t *e)
{
    clock_set_zone((int)lv_dropdown_get_selected(lv_event_get_target(e)));  // the face follows at its next refresh
}

static void on_bt_idle_dd(lv_event_t *e)
{
    static const int8_t BT_IDLE[] = {1, 2, 5, 10, 0};
    uint32_t i = lv_dropdown_get_selected(lv_event_get_target_obj(e));
    if (i < 5) settings_set_i32("bt_idle", BT_IDLE[i]);
}

static void on_anim_dd(lv_event_t *e)
{
    int m = (int)lv_dropdown_get_selected(lv_event_get_target_obj(e));
    settings_set_i32("anim", m);
    tower_anim_set_mode((tower_anim_mode_t)m);
}

static void on_open_wifi_list(lv_event_t *e)
{
    (void)e;
    s_wifi_return = lv_screen_active();
    if (!wifi_mgr_is_enabled()) {
        settings_set_wifi(true);
        wifi_mgr_set_enabled(true);
        sync_controls();
    }
    lv_obj_clean(s_list);
    lv_label_set_text(s_list_state, "Scanning...");
    wifi_mgr_scan_start();
    s_scan_pending = true;
    go(s_wifi_list, true);
}

// Restart? Yes / No - an overlay on the top layer
static lv_obj_t *s_restart_ov;

static void on_restart_no(lv_event_t *e)
{
    (void)e;
    if (s_restart_ov) lv_obj_delete_async(s_restart_ov);
    s_restart_ov = NULL;
}

static void on_restart_yes(lv_event_t *e)
{
    (void)e;
    ESP_LOGW("ui", "Restart button: restarting");
    storage_unmount_all();  // flush the SD card and the flash disk first
    gpio_set_level(GPIO_NUM_18, 0);  // vibration motor off
    esp_restart();
}

static void on_restart(lv_event_t *e)
{
    (void)e;
    if (s_restart_ov) return;
    s_restart_ov = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_restart_ov);
    lv_obj_set_size(s_restart_ov, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_restart_ov, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_restart_ov, LV_OPA_80, 0);
    lv_obj_add_flag(s_restart_ov, LV_OBJ_FLAG_CLICKABLE);  // swallow touches behind it
    lv_obj_t *card = lv_obj_create(s_restart_ov);
    lv_obj_set_size(card, 330, LV_SIZE_CONTENT);
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_border_width(card, 0, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_set_style_pad_all(card, 20, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 16, 0);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *t = lv_label_create(card);
    lv_label_set_text(t, LV_SYMBOL_REFRESH "  Restart the watch?");
    lv_obj_set_style_text_color(t, lv_color_hex(GL_TEXT), 0);
    lv_obj_t *row = lv_obj_create(card);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 12, 0);
    lv_obj_t *no = pill_button(row, "No", 135, 60);
    lv_obj_add_event_cb(no, on_restart_no, LV_EVENT_CLICKED, NULL);
    lv_obj_t *yes = pill_button(row, "Yes", 135, 60);
    lv_obj_set_style_bg_color(yes, lv_color_hex(0x5a1d1d), 0);
    lv_obj_add_event_cb(yes, on_restart_yes, LV_EVENT_CLICKED, NULL);
}

static void on_sleep_now(lv_event_t *e)
{
    (void)e;
    if (s_sleep_cb) {
        s_sleep_cb();
    }
}

static lv_obj_t *dropdown(lv_obj_t *parent, const char *opts, int w)
{
    lv_obj_t *dd = lv_dropdown_create(parent);
    lv_dropdown_set_options(dd, opts);
    lv_obj_set_width(dd, w);
    lv_obj_set_style_bg_color(dd, lv_color_hex(0x2c2c2e), 0);
    lv_obj_set_style_border_width(dd, 0, 0);
    lv_obj_set_style_text_color(dd, lv_color_hex(GL_TEXT), 0);
    lv_obj_t *list = lv_dropdown_get_list(dd);
    lv_obj_set_style_bg_color(list, lv_color_hex(0x2c2c2e), 0);
    lv_obj_set_style_text_color(list, lv_color_hex(GL_TEXT), 0);
    lv_obj_set_style_text_font(list, glass_font(22), 0);
    return dd;
}

static void build_settings(void)
{
    s_settings = new_screen();
    lv_obj_t *col = page(s_settings, "Settings", on_back_to_desktop);

    // Wi-Fi
    lv_obj_t *r = row(col, LV_SYMBOL_WIFI "  Wi-Fi");
    s_sw_wifi = lv_switch_create(r);
    if (settings_get_wifi()) lv_obj_add_state(s_sw_wifi, LV_STATE_CHECKED);
    lv_obj_add_event_cb(s_sw_wifi, on_wifi_switch, LV_EVENT_VALUE_CHANGED, NULL);
    s_wifi_state = small_label(r);
    s_btn_connect = lv_button_create(r);
    lv_obj_set_width(s_btn_connect, LV_PCT(100));
    lv_obj_set_style_bg_color(s_btn_connect, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_radius(s_btn_connect, 14, 0);
    lv_obj_t *bl = lv_label_create(s_btn_connect);
    lv_label_set_text(bl, "Connect...");
    lv_obj_center(bl);
    lv_obj_add_event_cb(s_btn_connect, on_open_wifi_list, LV_EVENT_CLICKED, NULL);

    // Brightness
    r = row(col, LV_SYMBOL_IMAGE "  Brightness");
    s_slider_val = lv_label_create(r);
    lv_label_set_text_fmt(s_slider_val, "%d %%", settings_get_brightness());
    lv_obj_t *bl50 = lv_obj_create(r);  // one line: the 50% button, then the slider
    lv_obj_remove_style_all(bl50);
    lv_obj_set_size(bl50, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bl50, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bl50, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bl50, 18, 0);
    lv_obj_set_style_pad_right(bl50, 14, 0);  // room for the knob at 100 % (it reaches past the slider's end)
    lv_obj_remove_flag(bl50, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *b50 = lv_button_create(bl50);
    lv_obj_set_style_bg_color(b50, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_radius(b50, 14, 0);
    lv_obj_set_style_pad_hor(b50, 12, 0);
    lv_obj_set_height(b50, 46);
    lv_obj_t *b50l = lv_label_create(b50);
    lv_label_set_text(b50l, "50%");
    lv_obj_center(b50l);  // like Connect...: centred both ways
    lv_obj_add_event_cb(b50, on_brightness_half, LV_EVENT_CLICKED, NULL);
    s_slider = lv_slider_create(bl50);
    lv_obj_set_flex_grow(s_slider, 1);
    lv_obj_set_style_margin_top(s_slider, 10, 0);
    lv_obj_set_style_margin_bottom(s_slider, 6, 0);
    lv_slider_set_range(s_slider, 10, 100);
    lv_slider_set_value(s_slider, settings_get_brightness(), LV_ANIM_OFF);
    lv_obj_add_event_cb(s_slider, on_slider, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_slider, on_slider, LV_EVENT_RELEASED, NULL);

    // Animations: the tower on the face / desktop (battery: Reduced and Off draw less)
    r = row(col, LV_SYMBOL_IMAGE "  Animations");
    lv_obj_t *dd_anim = dropdown(r, "Full\nReduced\nOff", 200);
    lv_dropdown_set_selected(dd_anim, settings_get_i32("anim", TOWER_ANIM_FULL));
    lv_obj_add_event_cb(dd_anim, on_anim_dd, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_t *an = small_label(r);
    lv_label_set_text(an, "Reduced: only the states (message, waiting, working). Off: nothing moves, "
                          "the dome's colour shows the state.");

    // Bluetooth
    r = row(col, LV_SYMBOL_BLUETOOTH "  Bluetooth");
    s_sw_bt = lv_switch_create(r);
    if (settings_get_bt()) lv_obj_add_state(s_sw_bt, LV_STATE_CHECKED);
    lv_obj_add_event_cb(s_sw_bt, on_bt_switch, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_t *bt_l = small_label(r);
    lv_label_set_text(bt_l, "Sleep without Claude Desktop");
    lv_obj_t *dd_bt = dropdown(r, "1 min\n2 min\n5 min\n10 min\nNever", 160);
    {
        static const int8_t BT_IDLE[] = {1, 2, 5, 10, 0};
        int cur_bt = settings_get_i32("bt_idle", 2);
        for (int i = 0; i < 5; i++)
            if (BT_IDLE[i] == cur_bt) lv_dropdown_set_selected(dd_bt, i);
    }
    lv_obj_add_event_cb(dd_bt, on_bt_idle_dd, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_t *bn = small_label(r);
    lv_label_set_text(bn, "With no Claude Desktop link for this long the watch may deep-sleep (Desktop reconnects "
                          "after the next wake-up). Never: always awake while Bluetooth is on.");

    // Sleep timer
    r = row(col, LV_SYMBOL_POWER "  Sleep timer");
    s_dd_sleep = dropdown(r, SLEEP_OPTIONS, 120);
    uint16_t cur = settings_get_sleep_s();
    for (uint32_t i = 0; i < sizeof(SLEEP_CHOICES) / sizeof(SLEEP_CHOICES[0]); i++) {
        if (SLEEP_CHOICES[i] == cur) lv_dropdown_set_selected(s_dd_sleep, i);
    }
    lv_obj_add_event_cb(s_dd_sleep, on_sleep_dd, LV_EVENT_VALUE_CHANGED, NULL);

    // Time zone (POSIX rules with daylight saving, main/clock.c); the clock itself comes from the RTC and NTP
    r = row(col, LV_SYMBOL_LOOP "  Time zone");
    {
        static char opts[CLOCK_ZONES_MAX_OPTS];
        if (!opts[0]) {
            for (int i = 0; i < CLOCK_ZONES_N; i++) {
                strlcat(opts, CLOCK_ZONES[i].label, sizeof(opts));
                if (i + 1 < CLOCK_ZONES_N) strlcat(opts, "\n", sizeof(opts));
            }
        }
        lv_obj_t *dd_tz = dropdown(r, opts, LV_PCT(100));
        lv_dropdown_set_selected(dd_tz, clock_zone());
        lv_obj_add_event_cb(dd_tz, on_tz_dd, LV_EVENT_VALUE_CHANGED, NULL);
    }

    // Wake up: BOOT button and/or movement (raise wrist / double shake)
    lv_obj_t *wt = small_label(col);
    lv_label_set_text(wt, LV_SYMBOL_EYE_OPEN "  WAKE UP");
    r = row(col, "BOOT button");
    s_sw_wk_btn = lv_switch_create(r);
    if (settings_get_i32("wk_btn", 1)) lv_obj_add_state(s_sw_wk_btn, LV_STATE_CHECKED);
    lv_obj_add_event_cb(s_sw_wk_btn, on_wake_src, LV_EVENT_VALUE_CHANGED, NULL);
    r = row(col, "Movement");
    s_sw_wk_mot = lv_switch_create(r);
    if (settings_get_i32("wk_mot", 1)) lv_obj_add_state(s_sw_wk_mot, LV_STATE_CHECKED);
    lv_obj_add_event_cb(s_sw_wk_mot, on_wake_src, LV_EVENT_VALUE_CHANGED, NULL);
    s_dd_wake = dropdown(r, "Raise Wrist\nDouble Shake", 200);
    lv_dropdown_set_selected(s_dd_wake, settings_get_gesture() == WRIST_GESTURE_RAISE ? 0 : 1);
    lv_obj_add_event_cb(s_dd_wake, on_wake_dd, LV_EVENT_VALUE_CHANGED, NULL);
    if (!settings_get_i32("wk_mot", 1)) lv_obj_add_state(s_dd_wake, LV_STATE_DISABLED);
    s_up_label = small_label(r);
    s_wk_note = small_label(col);
    lv_obj_set_style_text_color(s_wk_note, lv_color_hex(C_WARN), 0);
    lv_label_set_text(s_wk_note, "");

    lv_obj_t *snd = pill_button(col, LV_SYMBOL_VOLUME_MAX "  System Sounds", LV_PCT(100), 60);
    lv_obj_add_event_cb(snd, on_open_sounds, LV_EVENT_CLICKED, NULL);

    lv_obj_t *ch = pill_button(col, LV_SYMBOL_CHARGE "  Charge", LV_PCT(100), 60);  // charging mode
    lv_obj_add_event_cb(ch, on_open_charge, LV_EVENT_CLICKED, NULL);

    // Developer mode: test-only options (e.g. MCP timed checks below 15 min)
    lv_obj_t *dr = row(col, LV_SYMBOL_SETTINGS "  Developer mode");
    lv_obj_t *dsw = lv_switch_create(dr);
    if (settings_get_i32("dev_mode", 0)) lv_obj_add_state(dsw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(dsw, on_dev_mode, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_t *dn = small_label(col);
    lv_obj_set_width(dn, LV_PCT(100));
    lv_label_set_long_mode(dn, LV_LABEL_LONG_WRAP);
    lv_label_set_text(dn, "Developer mode: allows test settings, such as timed message checks more "
                          "often than every 15 min (they drain the battery fast).");

    lv_obj_t *sl = pill_button(col, "Sleep now", LV_PCT(100), 60);
    lv_obj_add_event_cb(sl, on_sleep_now, LV_EVENT_CLICKED, NULL);

    // Restart: a full software reset (like power off and on, settings are kept)
    lv_obj_t *rs = pill_button(col, LV_SYMBOL_REFRESH "  Restart", LV_PCT(100), 60);
    lv_obj_set_style_bg_color(rs, lv_color_hex(0x5a1d1d), 0);
    lv_obj_add_event_cb(rs, on_restart, LV_EVENT_CLICKED, NULL);
}

static void wifi_state_text(lv_obj_t *label)
{
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    if (!wifi_mgr_is_enabled()) {
        lv_label_set_text(label, "Off");
    } else if (st.state == WIFI_MGR_CONNECTED) {
        lv_label_set_text_fmt(label, "Connected: %s\n%s  (%d dBm)%s", st.ssid, st.ip, st.rssi,
                              st.time_synced ? "\nTime synced" : "");
    } else if (st.state == WIFI_MGR_CONNECTING || st.state == WIFI_MGR_FAILED) {
        lv_label_set_text_fmt(label, "%s %s", wifi_mgr_state_str(st.state), st.ssid);
    } else {
        lv_label_set_text(label, wifi_mgr_state_str(st.state));
    }
}

static void update_settings(float face_up)
{
    wifi_state_text(s_wifi_state);
    // follow the real Wi-Fi state (message check switches it on and off by itself)
    if (!lv_obj_has_state(s_sw_wifi, LV_STATE_PRESSED)) set_checked(s_sw_wifi, wifi_mgr_is_enabled());
    if (wifi_mgr_is_enabled() && !settings_get_wifi()) {
        lv_label_set_text_fmt(s_wifi_state, "%s\n(checking messages)", lv_label_get_text(s_wifi_state));
    }
    lv_label_set_text_fmt(s_up_label, "face-up now: %.2f", (double)face_up);
}

/* ---------- desktop pages: Wi-Fi, Battery, Brightness ---------- */

/* ---------- Wi-Fi list + password ---------- */

static void on_rescan(lv_event_t *e)
{
    (void)e;
    lv_obj_clean(s_list);
    lv_label_set_text(s_list_state, "Scanning...");
    wifi_mgr_scan_start();
    s_scan_pending = true;
}

/* a network in the list: its name and what is known about it (PSRAM, LVGL task only) */
typedef struct { char ssid[33]; uint8_t auth; bool in_range, known, autojoin; } net_row_t;
static EXT_RAM_BSS_ATTR net_row_t s_rows[WIFI_MGR_MAX_APS + WIFI_MGR_MAX_KNOWN];
static int s_rows_n;
static lv_obj_t *s_wifi_net, *s_net_title, *s_net_info, *s_net_connect, *s_net_auto;
static int s_net_row;

static void open_net(int i);

static void on_pick_network(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= s_rows_n) return;
    if (s_rows[i].known) {  // a saved network: details (connect, auto-join, forget)
        open_net(i);
        return;
    }
    strlcpy(s_pass_ssid, s_rows[i].ssid, sizeof(s_pass_ssid));
    lv_label_set_text(s_pass_title, s_pass_ssid);
    lv_textarea_set_text(s_pass_ta, "");
    lv_label_set_text(s_pass_state, s_rows[i].auth == WIFI_AUTH_OPEN ? "Open network: no password, press OK" : "");
    go(s_wifi_pass, true);
}

static void net_info_text(void)
{
    const net_row_t *r = &s_rows[s_net_row];
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    bool now = st.state == WIFI_MGR_CONNECTED && !strcmp(st.ssid, r->ssid);
    lv_label_set_text_fmt(s_net_info, "%s  ·  %s", wifi_mgr_auth_str(r->auth),
                          now ? "Connected" : r->in_range ? "In range" : "Not in range");
    if (r->in_range && !now) lv_obj_remove_state(s_net_connect, LV_STATE_DISABLED);
    else lv_obj_add_state(s_net_connect, LV_STATE_DISABLED);
}

static void open_net(int i)
{
    s_net_row = i;
    lv_label_set_text(s_net_title, s_rows[i].ssid);
    if (s_rows[i].autojoin) lv_obj_add_state(s_net_auto, LV_STATE_CHECKED);
    else lv_obj_remove_state(s_net_auto, LV_STATE_CHECKED);
    net_info_text();
    go(s_wifi_net, true);
}

static void on_net_back(lv_event_t *e) { (void)e; go(s_wifi_list, false); }

static void on_net_connect(lv_event_t *e)
{
    (void)e;
    if (wifi_mgr_connect_known(s_rows[s_net_row].ssid)) {
        settings_set_wifi(true);
        sync_controls();
        ui_toast("Connecting...");
        go(s_wifi_return ? s_wifi_return : s_settings, false);
    }
}

static void on_net_auto(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    s_rows[s_net_row].autojoin = on;
    wifi_mgr_set_autojoin(s_rows[s_net_row].ssid, on);
}

static void on_rescan(lv_event_t *e);
static void on_net_forget(lv_event_t *e)
{
    wifi_mgr_forget(s_rows[s_net_row].ssid);
    sync_controls();
    ui_toast("Network forgotten");
    go(s_wifi_list, false);
    on_rescan(e);
}

static void build_wifi_net(void)
{
    s_wifi_net = new_screen();
    lv_obj_remove_flag(s_wifi_net, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *back = pill_button(s_wifi_net, LV_SYMBOL_LEFT, 64, 52);
    lv_obj_align(back, LV_ALIGN_TOP_LEFT, 34, 28);
    lv_obj_add_event_cb(back, on_net_back, LV_EVENT_CLICKED, NULL);
    s_net_title = lv_label_create(s_wifi_net);
    lv_obj_set_width(s_net_title, 250);
    lv_label_set_long_mode(s_net_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_net_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_net_title, glass_font(24), 0);
    lv_obj_align(s_net_title, LV_ALIGN_TOP_MID, 0, 40);
    s_net_info = small_label(s_wifi_net);
    lv_obj_set_width(s_net_info, 360);
    lv_obj_set_style_text_align(s_net_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_net_info, LV_ALIGN_TOP_MID, 0, 96);

    s_net_connect = lv_button_create(s_wifi_net);
    lv_obj_set_size(s_net_connect, 300, 64);
    lv_obj_set_style_bg_color(s_net_connect, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_radius(s_net_connect, 18, 0);
    lv_obj_align(s_net_connect, LV_ALIGN_TOP_MID, 0, 150);
    lv_obj_t *l = lv_label_create(s_net_connect);
    lv_label_set_text(l, LV_SYMBOL_WIFI "  Connect");
    lv_obj_center(l);
    lv_obj_add_event_cb(s_net_connect, on_net_connect, LV_EVENT_CLICKED, NULL);

    lv_obj_t *r = lv_obj_create(s_wifi_net);
    lv_obj_set_size(r, 300, 70);
    lv_obj_set_style_bg_color(r, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_radius(r, 18, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(r, LV_ALIGN_TOP_MID, 0, 234);
    l = lv_label_create(r);
    lv_label_set_text(l, "Auto-join");
    lv_obj_set_style_text_color(l, lv_color_hex(GL_TEXT), 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 6, 0);
    s_net_auto = lv_switch_create(r);
    lv_obj_align(s_net_auto, LV_ALIGN_RIGHT_MID, -4, 0);
    lv_obj_add_event_cb(s_net_auto, on_net_auto, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *f = lv_button_create(s_wifi_net);
    lv_obj_set_size(f, 300, 64);
    lv_obj_set_style_bg_color(f, lv_color_hex(0x5a1d1d), 0);
    lv_obj_set_style_radius(f, 18, 0);
    lv_obj_align(f, LV_ALIGN_TOP_MID, 0, 324);
    l = lv_label_create(f);
    lv_label_set_text(l, LV_SYMBOL_TRASH "  Forget");
    lv_obj_center(l);
    lv_obj_add_event_cb(f, on_net_forget, LV_EVENT_CLICKED, NULL);
}

static void build_wifi_list(void)
{
    s_wifi_list = new_screen();
    lv_obj_t *back = pill_button(s_wifi_list, LV_SYMBOL_LEFT, 64, 52);
    lv_obj_align(back, LV_ALIGN_TOP_LEFT, 34, 28);
    lv_obj_add_event_cb(back, on_back_from_wifi_list, LV_EVENT_CLICKED, NULL);
    lv_obj_t *t = lv_label_create(s_wifi_list);
    lv_label_set_text(t, "Networks");
    lv_obj_set_style_text_font(t, glass_font(26), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 34);
    lv_obj_t *re = pill_button(s_wifi_list, LV_SYMBOL_REFRESH, 64, 52);
    lv_obj_align(re, LV_ALIGN_TOP_RIGHT, -34, 28);
    lv_obj_add_event_cb(re, on_rescan, LV_EVENT_CLICKED, NULL);

    s_list_state = small_label(s_wifi_list);
    lv_obj_set_width(s_list_state, 360);
    lv_obj_align(s_list_state, LV_ALIGN_TOP_MID, 0, 86);

    s_list = lv_list_create(s_wifi_list);
    lv_obj_set_size(s_list, 380, 370);
    lv_obj_align(s_list, LV_ALIGN_TOP_MID, 0, 116);
    lv_obj_set_style_bg_opa(s_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_list, 0, 0);
    lv_obj_set_style_pad_row(s_list, 6, 0);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
}

static void fill_wifi_list(void)
{
    static EXT_RAM_BSS_ATTR wifi_mgr_ap_t aps[WIFI_MGR_MAX_APS];
    int n = wifi_mgr_scan_results(aps, WIFI_MGR_MAX_APS);
    if (n < 0) {
        return;  // still scanning
    }
    s_scan_pending = false;
    static EXT_RAM_BSS_ATTR wifi_mgr_known_t known[WIFI_MGR_MAX_KNOWN];
    int nk = wifi_mgr_known_list(known, WIFI_MGR_MAX_KNOWN);
    lv_label_set_text_fmt(s_list_state, n ? "Tap a network" : "No networks found");
    s_rows_n = 0;
    for (int i = 0; i < n + nk; i++) {
        net_row_t *r = &s_rows[s_rows_n];
        if (i < n) {  // in range
            strlcpy(r->ssid, aps[i].ssid, sizeof(r->ssid));
            r->auth = aps[i].auth;
            r->in_range = true;
            r->known = aps[i].known;
            r->autojoin = true;
            for (int j = 0; j < nk; j++)
                if (!strcmp(known[j].ssid, r->ssid)) r->autojoin = known[j].autojoin;
        } else {      // saved, not in range
            const wifi_mgr_known_t *k = &known[i - n];
            bool seen = false;
            for (int j = 0; j < n; j++) seen |= !strcmp(aps[j].ssid, k->ssid);
            if (seen) continue;
            if (s_rows_n == n) lv_list_add_text(s_list, "Saved, not in range");
            strlcpy(r->ssid, k->ssid, sizeof(r->ssid));
            r->auth = k->auth;
            r->in_range = false;
            r->known = true;
            r->autojoin = k->autojoin;
        }
        lv_obj_t *b = lv_list_add_button(s_list, r->auth == WIFI_AUTH_OPEN ? LV_SYMBOL_WARNING : LV_SYMBOL_WIFI,
                                         r->ssid);
        lv_obj_set_style_bg_color(b, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_text_color(b, lv_color_hex(r->in_range ? GL_TEXT : 0x8e8e93), 0);
        lv_obj_set_style_radius(b, 14, 0);
        lv_obj_set_style_pad_ver(b, 14, 0);
        lv_obj_t *sec = lv_label_create(b);  // security, and a tick for a saved network
        lv_label_set_text_fmt(sec, "%s%s", wifi_mgr_auth_str(r->auth), r->known ? "  " LV_SYMBOL_OK : "");
        lv_obj_set_style_text_font(sec, glass_font(16), 0);
        lv_obj_set_style_text_color(sec, lv_color_hex(r->known ? C_ACCENT : 0x8e8e93), 0);
        lv_obj_add_event_cb(b, on_pick_network, LV_EVENT_CLICKED, (void *)(intptr_t)s_rows_n);
        s_rows_n++;
    }
}

static void on_kb_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) {
        wifi_mgr_connect(s_pass_ssid, lv_textarea_get_text(s_pass_ta));
        settings_set_wifi(true);
        sync_controls();
        go(s_wifi_return ? s_wifi_return : s_settings, false);
    } else if (code == LV_EVENT_CANCEL) {
        go(s_wifi_list, false);
    }
}

static void on_show_pass(lv_event_t *e)
{
    lv_obj_t *b = lv_event_get_target_obj(e);
    bool show = lv_obj_has_state(b, LV_STATE_CHECKED);
    lv_textarea_set_password_mode(s_pass_ta, !show);
}

static void build_wifi_pass(void)
{
    s_wifi_pass = new_screen();
    lv_obj_remove_flag(s_wifi_pass, LV_OBJ_FLAG_SCROLLABLE);
    s_pass_title = lv_label_create(s_wifi_pass);
    lv_obj_set_style_text_font(s_pass_title, glass_font(24), 0);
    lv_obj_align(s_pass_title, LV_ALIGN_TOP_MID, 0, 30);

    s_pass_ta = lv_textarea_create(s_wifi_pass);
    lv_textarea_set_one_line(s_pass_ta, true);
    lv_textarea_set_password_mode(s_pass_ta, true);
    lv_textarea_set_placeholder_text(s_pass_ta, "Password");
    lv_obj_set_width(s_pass_ta, 290);
    lv_obj_align(s_pass_ta, LV_ALIGN_TOP_MID, -36, 72);

    lv_obj_t *eye = lv_button_create(s_wifi_pass);
    lv_obj_add_flag(eye, LV_OBJ_FLAG_CHECKABLE);
    lv_obj_set_size(eye, 60, 50);
    lv_obj_set_style_bg_color(eye, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_color(eye, lv_color_hex(C_ACCENT), LV_STATE_CHECKED);
    lv_obj_align_to(eye, s_pass_ta, LV_ALIGN_OUT_RIGHT_MID, 10, 0);
    lv_obj_t *el = lv_label_create(eye);
    lv_label_set_text(el, LV_SYMBOL_EYE_OPEN);
    lv_obj_center(el);
    lv_obj_add_event_cb(eye, on_show_pass, LV_EVENT_VALUE_CHANGED, NULL);

    s_pass_state = small_label(s_wifi_pass);
    lv_obj_set_width(s_pass_state, 360);
    lv_obj_align(s_pass_state, LV_ALIGN_TOP_MID, 0, 134);
    lv_label_set_text(s_pass_state, "");

    lv_obj_t *kb = lv_keyboard_create(s_wifi_pass);
    lv_obj_set_size(kb, 410, 300);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, s_pass_ta);
    lv_obj_add_event_cb(kb, on_kb_event, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(kb, on_kb_event, LV_EVENT_CANCEL, NULL);
}

void ui_go_desktop(void) { go(s_desktop, false); }
void ui_go_face(void) { go(s_face, false); }
void ui_go_wifi_page(void) { sync_controls(); go(s_settings, true); }  // Wi-Fi is in Settings
void ui_go_settings(void) { sync_controls(); go(s_settings, false); }  // back from a Settings sub-page
lv_obj_t *ui_settings_screen(void) { return s_settings; }

/* ---------- screen off while awake ---------- */

static lv_obj_t *s_wake_overlay;
static bool s_screen_off;
// lit screen: full CPU speed and no light sleep (drawing, touch); released while dark
static esp_pm_lock_handle_t s_pm_screen;
static void pm_screen(bool lit)
{
    if (!s_pm_screen && esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "screen", &s_pm_screen) != ESP_OK) return;
    if (lit) esp_pm_lock_acquire(s_pm_screen);
    else esp_pm_lock_release(s_pm_screen);
}

static void on_wake_touch(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_wait_release(in);  // this touch must not press anything underneath
    ui_screen_on();
}

void ui_screen_off(void)
{
    if (s_screen_off) return;
    s_screen_off = true;
    pm_screen(false);
    bsp_display_brightness_set(0);
    display_panel_on(false);
    // full-screen catcher on the top layer swallows the waking touch
    s_wake_overlay = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_wake_overlay);
    lv_obj_set_size(s_wake_overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_add_flag(s_wake_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_wake_overlay, on_wake_touch, LV_EVENT_PRESSED, NULL);
}

void ui_screen_on(void)
{
    if (!s_screen_off) return;
    s_screen_off = false;
    pm_screen(true);
    display_panel_on(true);
    bsp_display_brightness_set(settings_get_brightness());
    if (s_wake_overlay) {
        lv_obj_delete_async(s_wake_overlay);
        s_wake_overlay = NULL;
    }
    lv_display_trigger_activity(NULL);
}

bool ui_screen_is_off(void) { return s_screen_off; }

// the background flight runs only while the face or desktop shows (also during the
// slide between them) and the screen is on
static bool sky_visible(void)
{
    if (s_screen_off) return false;
    lv_obj_t *a = lv_screen_active(), *p = lv_display_get_screen_prev(NULL);
    bool home_a = a == s_face || a == s_desktop;
    bool home_p = p == s_face || p == s_desktop;
    return home_a && (!p || home_p);  // not while sliding to / from an app screen
}

static lv_obj_t *s_note;

static void on_note_ok(lv_event_t *e)
{
    (void)e;
    if (s_note) {
        lv_obj_delete_async(s_note);
        s_note = NULL;
    }
}

void ui_notify(const char *text, bool vibrate)
{
    bsp_display_lock(0);
    ui_screen_on();
    if (s_note) lv_obj_delete(s_note);
    s_note = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_note, 360, LV_SIZE_CONTENT);
    lv_obj_center(s_note);
    lv_obj_set_style_bg_color(s_note, lv_color_hex(0x1c1c1e), 0);
    lv_obj_set_style_border_color(s_note, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_border_width(s_note, 2, 0);
    lv_obj_set_style_radius(s_note, 22, 0);
    lv_obj_set_style_pad_all(s_note, 18, 0);
    lv_obj_set_flex_flow(s_note, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_note, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *h = lv_label_create(s_note);
    lv_label_set_text(h, LV_SYMBOL_BELL "  Message");
    lv_obj_set_style_text_color(h, lv_color_hex(C_ACCENT), 0);
    lv_obj_t *t = lv_label_create(s_note);
    lv_obj_set_width(t, 320);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(t, lv_color_hex(GL_TEXT), 0);
    lv_label_set_text(t, text);
    lv_obj_t *b = pill_button(s_note, "OK", 140, 54);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_ACCENT), 0);
    lv_obj_add_event_cb(b, on_note_ok, LV_EVENT_CLICKED, NULL);
    lv_display_trigger_activity(NULL);
    bsp_display_unlock();
    if (vibrate) {
        alert_buzz(250);
        vTaskDelay(pdMS_TO_TICKS(150));
        alert_buzz(250);
    }
}

/* ---------- navigation: swipe right = back ---------- */

static void on_gesture(lv_event_t *e)
{
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(in);
    lv_obj_t *target = (lv_obj_t *)lv_event_get_user_data(e);
    lv_obj_t *scr = lv_event_get_current_target_obj(e);
    if (dir == LV_DIR_RIGHT && target) {
        lv_indev_wait_release(in);
        go(target, false);
    } else if (dir == LV_DIR_LEFT && scr == s_face) {
        lv_indev_wait_release(in);
        go(s_desktop, true);
    }
}

// swipe right on `scr` goes back to `back` (NULL: no back)
void swipe_back(lv_obj_t *scr, lv_obj_t *back)
{
    lv_obj_add_event_cb(scr, on_gesture, LV_EVENT_GESTURE, back);
}

/* ---------- public ---------- */

void ui_init(const char *wake_info, ui_sleep_cb_t on_sleep_now)
{
    pm_screen(true);  // the screen starts lit (a dark timed wake-up is short anyway)
    s_sleep_cb = on_sleep_now;
    s_wake_info = wake_info;
    s_pwr_ok = power_read(&s_pwr) == ESP_OK;
    // Dark theme: the default (light) theme gives every container black text,
    // which was invisible on the dark cards.
    lv_display_t *disp = lv_display_get_default();
    lv_theme_t *th = lv_theme_default_init(disp, lv_color_hex(C_ACCENT), lv_palette_main(LV_PALETTE_GREY),
                                           true, glass_font(22));
    lv_display_set_theme(disp, th);
    glass_theme_install(disp);  // lists, keyboard, text areas, dropdowns, rollers in the glass theme
    // the layers above / below the screens were created before the theme: give them the
    // watch's typeface too (message box, Claude's questions, dropdown lists live there)
    lv_obj_t *layers[] = {lv_layer_top(), lv_layer_sys(), lv_layer_bottom()};
    for (int i = 0; i < 3; i++) {
        lv_obj_set_style_text_font(layers[i], glass_font(22), 0);
        lv_obj_set_style_text_color(layers[i], lv_color_hex(GL_TEXT), 0);
    }
    // fixed background under the (transparent) watch face and desktop: when they
    // slide, only the text and icons move
    extern const lv_image_dsc_t face_bg;
    lv_obj_t *bl = lv_layer_bottom();
    lv_obj_set_style_bg_opa(bl, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bl, lv_color_hex(GL_BG), 0);
    lv_obj_t *bimg = lv_image_create(bl);
    lv_image_set_src(bimg, &face_bg);
    lv_obj_set_pos(bimg, 0, 0);
    tower_anim_init(bl, sky_visible);  // the tower shows the message state
    build_face();
    build_desktop();
    build_info();
    build_settings();
    sync_controls();
    build_wifi_list();
    build_wifi_pass();
    build_wifi_net();
    ui_files_build();
    ui_walkie_build();
    ui_level_build();
    ui_time_build();
    ui_mcp_build();
    ui_charge_build();
    ui_sounds_build();

    swipe_back(s_face, NULL);  // swipe left -> desktop (handled in on_gesture)
    swipe_back(s_desktop, s_face);
    swipe_back(s_info, s_desktop);
    swipe_back(s_settings, s_desktop);
    lv_screen_load(s_face);
    dir_show();  // every start = wake-up from deep sleep: the screen types itself out
    ui_tick(0);
}

void ui_tick(float face_up)
{
    lv_obj_t *act = lv_screen_active();
    s_tick++;
    buddy_ui_tick();

    if (s_tick % 10 == 1) {  // every ~2 s
        s_pwr_ok = power_read(&s_pwr) == ESP_OK;
    }

    if (act == s_face) {
        // the face updates itself (directives_face.c)
    } else if (act == s_info) {
        if (s_tick % 5 == 0) update_info();
    } else if (act == s_settings) {
        update_settings(face_up);
    } else if (act == s_wifi_list) {
        if (s_scan_pending) fill_wifi_list();
    }
    ui_files_tick(act);
    ui_walkie_tick(act);
    ui_charge_tick(act);
    ui_time_tick(act);
    ui_mcp_tick(act);
}

/* ---------- toast: a short note at the bottom that goes away by itself ---------- */

static void toast_done(lv_timer_t *t)
{
    lv_obj_delete((lv_obj_t *)lv_timer_get_user_data(t));
    lv_timer_delete(t);
}

void ui_toast(const char *text)
{
    lv_obj_t *n = lv_label_create(lv_layer_top());
    lv_label_set_text(n, text);
    lv_label_set_long_mode(n, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_max_width(n, 340, 0);
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(n, glass_font(22), 0);
    lv_obj_set_style_text_color(n, lv_color_hex(GL_TEXT), 0);
    lv_obj_set_style_bg_color(n, lv_color_hex(GL_BG), 0);
    lv_obj_set_style_bg_opa(n, 235, 0);
    lv_obj_set_style_border_color(n, lv_color_hex(GL_MARK), 0);
    lv_obj_set_style_border_width(n, 2, 0);
    lv_obj_set_style_radius(n, 18, 0);
    lv_obj_set_style_pad_hor(n, 18, 0);
    lv_obj_set_style_pad_ver(n, 10, 0);
    lv_obj_align(n, LV_ALIGN_BOTTOM_MID, 0, -70);
    lv_timer_create(toast_done, 2500, n);
}
