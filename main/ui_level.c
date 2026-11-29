// Spirit level app: bubble level when the watch lies flat, line level when it
// stands on an edge. Calibrate stores the current position as zero.
#include "ui_level.h"

#include <math.h>
#include <stdio.h>

#include "esp_log.h"
#include "level_math.h"
#include "settings.h"
#include "glass_theme.h"
#include "ui_common.h"

// blue glass palette (like the rest of the watch): liquid, scale marks, bubble
#define LV_LIQ_HI    0x3f86b4   // liquid, lit middle
#define LV_LIQ_LO    0x0f2c44   // liquid at the rim
#define LV_SCALE     0x0b2236   // scale rings / cross lines
#define LV_SCALE_DK  0x06182a   // the "level" ring, tube marks
#define LV_BUB_HI    0xeefaff   // bubble highlight
#define LV_BUB_LO    0x9fdcff   // bubble body (glass text colour)
#define LV_BUB_RIM   0x3a7aa8   // bubble rim
#define LV_OK_BRIGHT 0xffffff   // level: bubble rim and reading light up
#include "wrist_wake.h"

#define DIAL        220                // bubble dial diameter (px); leaves room for the reading + buttons
#define DEG_FULL    10.0f              // tilt that reaches the dial edge
#define PX_PER_DEG  ((DIAL / 2 - 26) / DEG_FULL)
#define BUBBLE      44
#define LEVEL_OK    1.0f               // degrees: bubble turns green

static lv_obj_t *s_scr, *s_dial, *s_bubble, *s_vial, *s_vbubble, *s_deg, *s_sub, *s_cal_btn;
static lv_timer_t *s_timer;
static level_vec_t s_g = {0, 0, -1};
// "in use" detection: the screen stays on while the tilt keeps changing; still for
// STILL_MS (left on a table, or the measurement is done) -> the normal sleep timer runs
#define STILL_DEG 0.2f
#define STILL_MS  60000u
static level_vec_t s_move_ref = {0, 0, -1};
static uint32_t s_move_ms;
static float s_off_r, s_off_u, s_off_e;
static level_reading_t s_last;
static int s_cal;                  // two-position calibration step (see cal_tick)
static void cal_finish(const char *msg);
static bool cal_tick(level_vec_t g);
static lv_obj_t *s_axes;

/* "Axes" procedure: flat -> raise RIGHT edge -> flat -> raise TOP edge.
 * Each step advances by itself after the watch is held still for ~1 s. */
static int s_step;                 // 0 = off, 1..4
static int s_still;                // ticks the reading has been steady
static level_vec_t s_prev, s_flat, s_d_right;
static const char *STEP_TEXT[] = {
    "",
    "1/4  Lay the watch FLAT and keep it still",
    "2/4  Raise the RIGHT edge (about 20\xC2\xB0) and hold - or press Next",
    "3/4  Lay it FLAT again",
    "4/4  Raise the TOP edge (about 20\xC2\xB0) and hold - or press Next",
};

static void map_save(level_map_t m)
{
    settings_set_i32("lvl_map", 1 | (m.swap_xy << 1) | (m.inv_right << 2) | (m.inv_up << 3));
}

static void map_load(void)
{
    int32_t v = settings_get_i32("lvl_map", 0);
    level_map_t m = {0};
    if (v & 1) {
        m = (level_map_t){.swap_xy = (v >> 1) & 1, .inv_right = (v >> 2) & 1, .inv_up = (v >> 3) & 1};
    }
    // One-time fix (2026-11-18, observed on the watch): right/left and up/down
    // were exchanged with correct signs -> swap the axes of the map in use.
    if (!settings_get_flag("lvl_fix1")) {
        bool ir = m.inv_right;
        m.swap_xy = !m.swap_xy;
        m.inv_right = m.inv_up;
        m.inv_up = ir;
        map_save(m);
        settings_set_i32("lvl_r", 0);
        settings_set_i32("lvl_u", 0);
        settings_set_flag("lvl_fix1", true);
    }
    level_set_map(m);
    ESP_LOGI("level", "axis map: swap %d, inv_right %d, inv_up %d", m.swap_xy, m.inv_right, m.inv_up);
}

static void buttons_idle(void)
{
    lv_label_set_text(lv_obj_get_child(s_cal_btn, 0), "Calibrate");
    lv_label_set_text(lv_obj_get_child(s_axes, 0), "Axes");
}

static void buttons_busy(void)
{
    lv_label_set_text(lv_obj_get_child(s_cal_btn, 0), "Cancel");
    lv_label_set_text(lv_obj_get_child(s_axes, 0), "Next " LV_SYMBOL_RIGHT);
}

static void axes_finish(const char *msg)
{
    s_step = 0;
    lv_label_set_text(s_sub, msg);
    buttons_idle();
}

// Try to complete the current Axes step. manual = "Next" was pressed.
static void axes_advance(level_vec_t raw, bool manual)
{
    float fx = raw.x - s_flat.x, fy = raw.y - s_flat.y;
    bool flat = fabsf(raw.x) < 0.12f && fabsf(raw.y) < 0.12f && raw.z < -0.9f;
    bool tilted = sqrtf(fx * fx + fy * fy) > 0.17f;  // > ~10 degrees from flat
    switch (s_step) {
    case 1:
    case 3:
        if (flat) { s_flat = raw; s_step++; s_still = 0; }
        else if (manual) lv_label_set_text(s_sub, "Not flat yet - lay the watch flat");
        break;
    case 2:
        if (tilted) { s_d_right = (level_vec_t){fx, fy, 0}; s_step++; s_still = 0; }
        else if (manual) lv_label_set_text(s_sub, "Raise the RIGHT edge more (10\xC2\xB0 or more)");
        break;
    case 4:
        if (tilted) {
            level_map_t m;
            if (level_learn_map(s_d_right.x, s_d_right.y, fx, fy, &m)) {
                level_set_map(m);
                map_save(m);
                // old calibration was in the old axes: start from zero
                s_off_r = s_off_u = s_off_e = 0;
                settings_set_i32("lvl_r", 0);
                settings_set_i32("lvl_u", 0);
                settings_set_i32("lvl_e", 0);
                axes_finish(LV_SYMBOL_OK " Axes saved - now press Calibrate");
            } else {
                axes_finish("Could not tell the axes apart - try Axes again");
            }
        } else if (manual) {
            lv_label_set_text(s_sub, "Raise the TOP edge more (10\xC2\xB0 or more)");
        }
        break;
    }
}

// returns true while the procedure owns the screen texts
static bool axes_tick(level_vec_t raw)
{
    if (!s_step) return false;
    float d = fabsf(raw.x - s_prev.x) + fabsf(raw.y - s_prev.y) + fabsf(raw.z - s_prev.z);
    s_prev = raw;
    s_still = d < 0.05f ? s_still + 1 : 0;  // hand-held: allow some tremor
    lv_label_set_text_fmt(s_deg, "%d/4", s_step);
    lv_obj_set_style_text_color(s_deg, lv_color_hex(C_ACCENT), 0);
    if (s_still == 1) lv_label_set_text(s_sub, STEP_TEXT[s_step]);
    if (s_still >= 25) axes_advance(raw, false);  // ~1 s steady
    return true;
}

static void axes_start(void)
{
    s_step = 1;
    s_still = 0;
    lv_label_set_text(s_sub, STEP_TEXT[1]);
    buttons_busy();
}

static lv_obj_t *circle(lv_obj_t *parent, int d, uint32_t border, int bw)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, d, d);
    lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(border), 0);
    lv_obj_set_style_border_width(c, bw, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

static void update(lv_timer_t *t)
{
    (void)t;
    if (lv_screen_active() != s_scr) return;
    wrist_accel_t a;
    if (wrist_wake_read_accel(&a) != ESP_OK) return;
    level_vec_t now = {a.ax, a.ay, a.az};
    s_g = level_filter(s_g, now, 0.18f);  // ~25 Hz, smooth but responsive
    {   // moved more than STILL_DEG since the last movement? -> still in use
        float dot = s_g.x * s_move_ref.x + s_g.y * s_move_ref.y + s_g.z * s_move_ref.z;
        float n2 = (s_g.x * s_g.x + s_g.y * s_g.y + s_g.z * s_g.z) *
                   (s_move_ref.x * s_move_ref.x + s_move_ref.y * s_move_ref.y + s_move_ref.z * s_move_ref.z);
        float c = n2 > 0 ? dot / sqrtf(n2) : 1.0f;
        if (c > 1.0f) c = 1.0f;
        if (acosf(c) * 57.29578f > STILL_DEG) {
            s_move_ref = s_g;
            s_move_ms = lv_tick_get();
        }
    }
    s_last = level_compute(s_g, s_off_r, s_off_u, s_off_e);
    bool setup = axes_tick(s_g) || cal_tick(s_g);
    bool ok = s_last.total < LEVEL_OK;
    lv_color_t col = lv_color_hex(ok ? LV_OK_BRIGHT : GL_TEXT);

    if (s_last.mode == LEVEL_SURFACE) {
        lv_obj_remove_flag(s_dial, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_vial, LV_OBJ_FLAG_HIDDEN);
        // the bubble goes to the HIGH side: tilt_right > 0 = right edge raised -> bubble right.
        // (A minus sign here, added 2026-11-19, compensated an axis map learned with the
        // wrong sign; after the NVS reset of 2026-11-28 the map is right - the motion
        // tool checks it - and the minus sent the bubble to the low side.)
        float dx = s_last.tilt_right * PX_PER_DEG, dy = -s_last.tilt_up * PX_PER_DEG;  // screen y grows down
        float r = sqrtf(dx * dx + dy * dy), lim = DIAL / 2 - BUBBLE / 2 - 4;
        if (r > lim) { dx *= lim / r; dy *= lim / r; }
        lv_obj_align(s_bubble, LV_ALIGN_CENTER, (int)dx, (int)dy);
        lv_obj_set_style_border_color(s_bubble, ok ? lv_color_hex(LV_OK_BRIGHT) : lv_color_hex(LV_BUB_RIM), 0);
        if (!setup) {
            lv_label_set_text_fmt(s_deg, "%.1f\xC2\xB0", (double)s_last.total);
            // X: + = right side high;
            // second line: the sensor's own axes in g (lightly smoothed), before any mapping
            lv_label_set_text_fmt(s_sub, "X %+.1f\xC2\xB0    Y %+.1f\xC2\xB0\nSENSOR x%+.2f y%+.2f z%+.2f g",
                                  (double)s_last.tilt_right, (double)s_last.tilt_up, (double)s_g.x, (double)s_g.y,
                                  (double)s_g.z);
        }
    } else {
        lv_obj_add_flag(s_dial, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_vial, LV_OBJ_FLAG_HIDDEN);
        // the bubble goes to the HIGH side: edge > 0 = the right end is higher (atan2(right, up)),
        // so the bubble moves right (the old minus belonged to the wrong-sign axis map, see above)
        float dx = s_last.edge * PX_PER_DEG * 1.6f, lim = 118;  // stays inside the tube
        if (dx > lim) dx = lim;
        if (dx < -lim) dx = -lim;
        lv_obj_align(s_vbubble, LV_ALIGN_CENTER, (int)dx, 0);
        lv_obj_set_style_border_color(s_vbubble, ok ? lv_color_hex(LV_OK_BRIGHT) : lv_color_hex(LV_BUB_RIM), 0);
        if (!setup) {
            lv_label_set_text_fmt(s_deg, "%.1f\xC2\xB0", (double)s_last.edge);
            lv_label_set_text_fmt(s_sub, "Edge mode\nSENSOR x%+.2f y%+.2f z%+.2f g", (double)s_g.x, (double)s_g.y,
                                  (double)s_g.z);
        }
    }
    if (!setup) lv_obj_set_style_text_color(s_deg, col, 0);
}

/* Two-position calibration: measure, turn the watch 180 degrees on the same
 * spot, measure again. reading = surface_tilt + watch_error; after the turn
 * the surface tilt changes sign, so error = (A + B) / 2 and the surface tilt
 * = (A - B) / 2. Each step advances when the watch is held still ~1 s. */
// s_cal: 0 off, 1 = first position, 2 = wait for the turn, 3 = second position
static int s_cal_still;
static bool s_cal_moved;
static level_vec_t s_cal_prev;
static level_reading_t s_cal_a;

static void cal_finish(const char *msg)
{
    s_cal = 0;
    lv_label_set_text(s_sub, msg);
    buttons_idle();
}

static void cal_second(level_reading_t raw);

static bool cal_tick(level_vec_t g)
{
    if (!s_cal) return false;
    float d = fabsf(g.x - s_cal_prev.x) + fabsf(g.y - s_cal_prev.y) + fabsf(g.z - s_cal_prev.z);
    s_cal_prev = g;
    bool still_now = d < 0.02f;
    s_cal_still = still_now ? s_cal_still + 1 : 0;
    if (!still_now && d > 0.06f) s_cal_moved = true;
    level_reading_t raw = level_compute(g, 0, 0, 0);

    lv_obj_set_style_text_color(s_deg, lv_color_hex(C_ACCENT), 0);
    if (s_cal == 1) {
        lv_label_set_text(s_deg, "1/2");
        lv_label_set_text(s_sub, "Put the watch on the surface and keep it still (or press Next)");
        if (s_cal_still >= 25) {
            s_cal_a = raw;
            s_cal = 2;
            s_cal_moved = false;
            s_cal_still = 0;
        }
    } else {
        lv_label_set_text(s_deg, "2/2");
        lv_label_set_text(s_sub, "Turn the watch 180\xC2\xB0 on the same spot, then press Next");
        // turning the watch flat on the table does not change gravity, so the
        // turn cannot be detected reliably: auto only if it was lifted, else Next
        if (s_cal == 2 && s_cal_moved) s_cal = 3;
        if (s_cal == 3 && s_cal_still >= 25) cal_second(raw);
    }
    return true;
}

static void cal_second(level_reading_t raw)
{
    if (raw.mode != s_cal_a.mode) {
        cal_finish("Both positions must be the same way (flat or on the edge) - press Calibrate again");
        return;
    }
    char msg[96];
    if (raw.mode == LEVEL_SURFACE) {
        s_off_r = (s_cal_a.tilt_right + raw.tilt_right) / 2;
        s_off_u = (s_cal_a.tilt_up + raw.tilt_up) / 2;
        float sr = (s_cal_a.tilt_right - raw.tilt_right) / 2, su = (s_cal_a.tilt_up - raw.tilt_up) / 2;
        settings_set_i32("lvl_r", (int32_t)lroundf(s_off_r * 100));
        settings_set_i32("lvl_u", (int32_t)lroundf(s_off_u * 100));
        snprintf(msg, sizeof(msg), LV_SYMBOL_OK " Calibrated. Watch error %.1f\xC2\xB0, surface was %.1f\xC2\xB0 off",
                 (double)sqrtf(s_off_r * s_off_r + s_off_u * s_off_u), (double)sqrtf(sr * sr + su * su));
    } else {
        s_off_e = (s_cal_a.edge + raw.edge) / 2;
        settings_set_i32("lvl_e", (int32_t)lroundf(s_off_e * 100));
        snprintf(msg, sizeof(msg), LV_SYMBOL_OK " Calibrated. Watch error %.1f\xC2\xB0, surface was %.1f\xC2\xB0 off",
                 (double)fabsf(s_off_e), (double)fabsf((s_cal_a.edge - raw.edge) / 2));
    }
    cal_finish(msg);
}

static void cal_next(void)
{
    level_reading_t raw = level_compute(s_g, 0, 0, 0);
    if (s_cal == 1) {
        s_cal_a = raw;
        s_cal = 2;
        s_cal_moved = false;
        s_cal_still = 0;
    } else {
        cal_second(raw);
    }
}

// left button: Calibrate / Cancel
static void on_calibrate(lv_event_t *e)
{
    (void)e;
    if (s_cal) { cal_finish("Calibration cancelled"); return; }
    if (s_step) { axes_finish("Axes setup cancelled"); return; }
    s_cal = 1;
    s_cal_still = 0;
    s_cal_prev = s_g;
    buttons_busy();
}

// right button: Axes / Next
static void on_axes(lv_event_t *e)
{
    (void)e;
    if (s_cal) { cal_next(); return; }
    if (s_step) { axes_advance(s_g, true); return; }
    axes_start();
}

static void on_back(lv_event_t *e)
{
    (void)e;
    ui_go_desktop();
}

void ui_level_build(void)
{
    map_load();
    s_off_r = settings_get_i32("lvl_r", 0) / 100.0f;
    s_off_u = settings_get_i32("lvl_u", 0) / 100.0f;
    s_off_e = settings_get_i32("lvl_e", 0) / 100.0f;

    s_scr = new_screen();
    lv_obj_remove_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *back = pill_button(s_scr, LV_SYMBOL_LEFT, 64, 52);
    lv_obj_align(back, LV_ALIGN_TOP_LEFT, 34, 28);
    lv_obj_add_event_cb(back, on_back, LV_EVENT_CLICKED, NULL);
    lv_obj_t *t = lv_label_create(s_scr);
    lv_label_set_text(t, "LEVEL");
    lv_obj_set_style_text_font(t, glass_font(26), 0);
    lv_obj_set_style_text_letter_space(t, 2, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(GL_TEXT), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 18, 34);
    lv_obj_update_layout(t);
    glass_shadow_label(t);

    // bubble dial: a round vial of yellow-green liquid under glass, rings at
    // 1 and 5 degrees + cross, and an air bubble floating in it
    s_dial = circle(s_scr, DIAL, GL_MARK, 3);
    lv_obj_set_style_bg_opa(s_dial, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_dial, lv_color_hex(LV_LIQ_HI), 0);      // liquid: light in the middle...
    lv_obj_set_style_bg_grad_color(s_dial, lv_color_hex(LV_LIQ_LO), 0);  // ...darker towards the rim (domed)
    lv_obj_set_style_bg_grad_dir(s_dial, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_stop(s_dial, 70, 0);
    lv_obj_set_style_shadow_width(s_dial, 18, 0);
    lv_obj_set_style_shadow_offset_y(s_dial, 5, 0);
    lv_obj_set_style_shadow_color(s_dial, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(s_dial, 200, 0);
    lv_obj_align(s_dial, LV_ALIGN_TOP_MID, 0, 84);       // 84..304
    lv_obj_t *r5 = circle(s_dial, (int)(5 * PX_PER_DEG * 2 + BUBBLE), LV_SCALE, 2);
    lv_obj_set_style_border_opa(r5, 160, 0);
    lv_obj_center(r5);
    lv_obj_t *r1 = circle(s_dial, (int)(LEVEL_OK * PX_PER_DEG * 2 + BUBBLE + 4), LV_SCALE_DK, 3);
    lv_obj_center(r1);
    static lv_point_precise_t h[2] = {{0, DIAL / 2}, {DIAL, DIAL / 2}}, v[2] = {{DIAL / 2, 0}, {DIAL / 2, DIAL}};
    lv_obj_t *lh = lv_line_create(s_dial);
    lv_line_set_points(lh, h, 2);
    lv_obj_t *lv = lv_line_create(s_dial);
    lv_line_set_points(lv, v, 2);
    lv_obj_set_style_line_color(lh, lv_color_hex(LV_SCALE), 0);
    lv_obj_set_style_line_color(lv, lv_color_hex(LV_SCALE), 0);
    lv_obj_set_style_line_opa(lh, 140, 0);
    lv_obj_set_style_line_opa(lv, 140, 0);
    // glass over the liquid: a soft reflection on the upper half of the vial
    lv_obj_t *gl = lv_obj_create(s_dial);
    lv_obj_remove_style_all(gl);
    lv_obj_set_size(gl, DIAL - 70, DIAL / 2 - 20);
    lv_obj_set_style_radius(gl, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(gl, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(gl, lv_color_white(), 0);
    lv_obj_set_style_bg_grad_color(gl, lv_color_white(), 0);
    lv_obj_set_style_bg_grad_dir(gl, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(gl, 70, 0);
    lv_obj_set_style_bg_grad_opa(gl, 0, 0);
    lv_obj_align(gl, LV_ALIGN_TOP_MID, 0, 12);
    lv_obj_remove_flag(gl, LV_OBJ_FLAG_CLICKABLE);
    // the air bubble: pale, round, with a highlight
    s_bubble = circle(s_dial, BUBBLE, LV_BUB_RIM, 2);
    lv_obj_set_style_bg_opa(s_bubble, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_bubble, lv_color_hex(LV_BUB_HI), 0);
    lv_obj_set_style_bg_grad_color(s_bubble, lv_color_hex(LV_BUB_LO), 0);
    lv_obj_set_style_bg_grad_dir(s_bubble, LV_GRAD_DIR_VER, 0);
    lv_obj_t *bh = lv_obj_create(s_bubble);
    lv_obj_remove_style_all(bh);
    lv_obj_set_size(bh, 16, 8);
    lv_obj_set_style_radius(bh, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(bh, 230, 0);
    lv_obj_set_style_bg_color(bh, lv_color_white(), 0);
    lv_obj_align(bh, LV_ALIGN_TOP_LEFT, 9, 7);
    lv_obj_center(s_bubble);

    // line (vial) level for edge mode: a glass tube of yellow-green liquid
    // with an air bubble in it, like a real spirit level
    s_vial = lv_obj_create(s_scr);
    lv_obj_remove_style_all(s_vial);
    lv_obj_set_size(s_vial, 340, 70);
    lv_obj_set_style_radius(s_vial, 35, 0);
    lv_obj_set_style_bg_opa(s_vial, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_vial, lv_color_hex(LV_LIQ_HI), 0);      // liquid, lighter in the middle
    lv_obj_set_style_bg_grad_color(s_vial, lv_color_hex(LV_LIQ_LO), 0);
    lv_obj_set_style_bg_grad_dir(s_vial, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_stop(s_vial, 60, 0);
    lv_obj_set_style_border_color(s_vial, lv_color_hex(GL_MARK), 0);
    lv_obj_set_style_border_width(s_vial, 3, 0);
    lv_obj_set_style_shadow_width(s_vial, 14, 0);
    lv_obj_set_style_shadow_offset_y(s_vial, 4, 0);
    lv_obj_set_style_shadow_color(s_vial, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(s_vial, 180, 0);
    lv_obj_remove_flag(s_vial, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(s_vial, LV_ALIGN_TOP_MID, 0, 160);
    for (int i = 0; i < 2; i++) {  // the two level marks
        lv_obj_t *mk = lv_obj_create(s_vial);
        lv_obj_remove_style_all(mk);
        lv_obj_set_size(mk, 3, 70);
        lv_obj_set_style_bg_opa(mk, 200, 0);
        lv_obj_set_style_bg_color(mk, lv_color_hex(LV_SCALE_DK), 0);
        lv_obj_align(mk, LV_ALIGN_CENTER, i ? 50 : -50, 0);
    }
    // the air bubble: long, pale, with a little reflection on top
    s_vbubble = lv_obj_create(s_vial);
    lv_obj_remove_style_all(s_vbubble);
    lv_obj_set_size(s_vbubble, 92, 40);
    lv_obj_set_style_radius(s_vbubble, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_vbubble, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_vbubble, lv_color_hex(LV_BUB_HI), 0);
    lv_obj_set_style_bg_grad_color(s_vbubble, lv_color_hex(LV_BUB_LO), 0);
    lv_obj_set_style_bg_grad_dir(s_vbubble, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_width(s_vbubble, 2, 0);
    lv_obj_set_style_border_color(s_vbubble, lv_color_hex(LV_BUB_RIM), 0);
    lv_obj_remove_flag(s_vbubble, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *hl = lv_obj_create(s_vbubble);
    lv_obj_remove_style_all(hl);
    lv_obj_set_size(hl, 46, 9);
    lv_obj_set_style_radius(hl, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(hl, 220, 0);
    lv_obj_set_style_bg_color(hl, lv_color_white(), 0);
    lv_obj_align(hl, LV_ALIGN_TOP_MID, -6, 5);
    lv_obj_center(s_vbubble);
    lv_obj_add_flag(s_vial, LV_OBJ_FLAG_HIDDEN);

    s_deg = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_deg, glass_font(48), 0);
    lv_obj_align(s_deg, LV_ALIGN_TOP_MID, 0, 306);       // 306..358, under the dial
    lv_label_set_text(s_deg, "--");
    s_sub = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_sub, glass_font(20), 0);
    lv_obj_set_style_text_color(s_sub, lv_color_hex(C_DIM), 0);
    lv_obj_set_width(s_sub, 360);
    lv_label_set_long_mode(s_sub, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_sub, LV_ALIGN_TOP_MID, 0, 360);       // up to 2 lines, ends above the buttons (410)
    lv_label_set_text(s_sub, "");

    s_cal_btn = pill_button(s_scr, "Calibrate", 156, 48);
    lv_obj_align(s_cal_btn, LV_ALIGN_BOTTOM_MID, -84, -44);  // clear of the rounded corners
    lv_obj_add_event_cb(s_cal_btn, on_calibrate, LV_EVENT_CLICKED, NULL);
    s_axes = pill_button(s_scr, "Axes", 156, 48);
    lv_obj_align(s_axes, LV_ALIGN_BOTTOM_MID, 84, -44);
    lv_obj_add_event_cb(s_axes, on_axes, LV_EVENT_CLICKED, NULL);

    swipe_back(s_scr, NULL);
    s_timer = lv_timer_create(update, 40, NULL);
}

void ui_level_open(void)
{
    if (s_step) axes_finish("");
    if (s_cal) cal_finish("");
    s_move_ref = s_g;
    s_move_ms = lv_tick_get();  // a fresh minute on opening
    go(s_scr, true);
}

bool ui_level_active(void)
{
    // on screen and moved within the last minute (or setting up the axes / calibrating)
    if (!s_scr || lv_screen_active() != s_scr) return false;
    return s_step || s_cal || lv_tick_elaps(s_move_ms) < STILL_MS;
}
