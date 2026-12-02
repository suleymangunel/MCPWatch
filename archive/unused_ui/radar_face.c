#include "radar_face.h"
#include "glass_theme.h"

#include <math.h>
#include <stdio.h>
#include <sys/time.h>
#include <time.h>

#include "ui.h"

// phosphor greens
#define G_BRIGHT 0x39ff6a
#define G_MID    0x1fa64a
#define G_DIM    0x0d5a28
#define G_FAINT  0x06301a

#define R        175          // radar radius (px)
#define CX       205          // centre on the 410 x 502 screen
#define CY       200
#define PAD      6
#define TRAIL    30           // trail segments behind the sweep
#define TRAIL_DEG 2.0f        // spacing -> 60 degree afterglow
#define SWEEP_DPS 7.8f        // degrees per second: 30 % faster than one turn per minute (~46 s)
#define FRAME_MS 50           // 20 fps
#define GLOW_S   9.0f         // target afterglow after the sweep passes

static lv_obj_t *s_scr, *s_box, *s_time, *s_info;
static lv_obj_t *s_sweep[TRAIL + 1];
static lv_point_precise_t s_pts[TRAIL + 1][2];
static lv_obj_t *s_blip[2], *s_tag[2];
static float s_blip_ang[2], s_blip_r[2];
static double s_blip_hit[2];   // time the sweep last passed (s)
static float s_prev_sweep = -1;

static const float DEG = 3.14159265f / 180.0f;

// polar (degrees clockwise from north) -> box coordinates
static void polar(float ang, float r, float *x, float *y)
{
    *x = R + PAD + r * sinf(ang * DEG);
    *y = R + PAD - r * cosf(ang * DEG);
}

static lv_obj_t *ring(int radius, uint32_t col, int w)
{
    lv_obj_t *c = lv_obj_create(s_box);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, radius * 2, radius * 2);
    lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(col), 0);
    lv_obj_set_style_border_width(c, w, 0);
    lv_obj_center(c);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    return c;
}

static lv_obj_t *line(lv_point_precise_t *p, uint32_t col, int w)
{
    lv_obj_t *l = lv_line_create(s_box);
    lv_line_set_points(l, p, 2);
    lv_obj_set_style_line_color(l, lv_color_hex(col), 0);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static void build_static(void)
{
    // range rings
    ring(R, G_MID, 2);
    ring(R * 2 / 3, G_DIM, 1);
    ring(R / 3, G_DIM, 1);

    // cross + bearing ticks (static point arrays: LVGL keeps the pointer)
    static lv_point_precise_t cross[2][2], ticks[36][2];
    float x1, y1, x2, y2;
    for (int i = 0; i < 2; i++) {
        polar(i * 90.0f, R, &x1, &y1);
        polar(i * 90.0f + 180.0f, R, &x2, &y2);
        cross[i][0] = (lv_point_precise_t){x1, y1};
        cross[i][1] = (lv_point_precise_t){x2, y2};
        line(cross[i], G_FAINT, 1);
    }
    for (int i = 0; i < 36; i++) {
        float len = i % 3 == 0 ? 12 : 6;
        polar(i * 10.0f, R, &x1, &y1);
        polar(i * 10.0f, R - len, &x2, &y2);
        ticks[i][0] = (lv_point_precise_t){x1, y1};
        ticks[i][1] = (lv_point_precise_t){x2, y2};
        line(ticks[i], i % 3 == 0 ? G_MID : G_DIM, i % 3 == 0 ? 2 : 1);
    }
    static const char *brg[] = {"000", "090", "180", "270"};
    for (int i = 0; i < 4; i++) {
        lv_obj_t *l = label(s_box, glass_font(16), G_DIM);
        lv_label_set_text(l, brg[i]);
        polar(i * 90.0f + 7.0f, R - 26, &x1, &y1);
        lv_obj_set_pos(l, (int32_t)x1 - 14, (int32_t)y1 - 9);
    }
    // centre pip
    lv_obj_t *c = lv_obj_create(s_box);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 6, 6);
    lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(G_BRIGHT), 0);
    lv_obj_center(c);
}

static void build_targets(void)
{
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = lv_obj_create(s_box);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 12, 12);
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(G_BRIGHT), 0);
        lv_obj_set_style_shadow_color(b, lv_color_hex(G_BRIGHT), 0);
        lv_obj_set_style_shadow_width(b, 14, 0);
        lv_obj_set_style_shadow_spread(b, 1, 0);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
        s_blip[i] = b;
        s_tag[i] = label(s_box, glass_font(16), G_BRIGHT);
    }
}

static void build_sweep(void)
{
    for (int k = TRAIL; k >= 0; k--) {  // trail first, the bright head on top
        s_pts[k][0] = (lv_point_precise_t){R + PAD, R + PAD};
        s_pts[k][1] = s_pts[k][0];
        float f = 1.0f - (float)k / (TRAIL + 1);
        lv_obj_t *l = line(s_pts[k], k ? G_MID : G_BRIGHT, k ? 6 : 3);
        lv_obj_set_style_line_rounded(l, false, 0);
        lv_obj_set_style_line_opa(l, k ? (lv_opa_t)(150 * f * f) : LV_OPA_COVER, 0);
        s_sweep[k] = l;
    }
}

static double now_s(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec + tv.tv_usec / 1e6;
}

static bool passed(float prev, float cur, float target)
{
    // sweep moved clockwise from prev to cur (degrees, 0..360): did it cross target?
    if (prev < 0) return false;
    if (cur >= prev) return target > prev && target <= cur;
    return target > prev || target <= cur;  // wrapped through 000
}

static void frame(lv_timer_t *t)
{
    (void)t;
    if (lv_screen_active() != s_scr || ui_screen_is_off()) return;
    double now = now_s();
    time_t sec = (time_t)now;
    struct tm tm;
    localtime_r(&sec, &tm);
    float sweep = (float)fmod(now * SWEEP_DPS, 360.0);  // continuous, not tied to the seconds

    // targets: minute on the outer zone, hour on the inner one
    s_blip_ang[0] = (tm.tm_hour % 12) * 30.0f + tm.tm_min * 0.5f;
    s_blip_r[0] = R * 0.48f;
    s_blip_ang[1] = tm.tm_min * 6.0f + tm.tm_sec * 0.1f;
    s_blip_r[1] = R * 0.80f;

    for (int i = 0; i < 2; i++) {
        if (passed(s_prev_sweep, sweep, s_blip_ang[i])) s_blip_hit[i] = now;
        float age = (float)(now - s_blip_hit[i]);
        float glow = s_blip_hit[i] ? expf(-age / GLOW_S) : 0.0f;
        lv_opa_t o = (lv_opa_t)(60 + 195 * glow);
        float x, y;
        polar(s_blip_ang[i], s_blip_r[i], &x, &y);
        lv_obj_set_pos(s_blip[i], (int32_t)x - 6, (int32_t)y - 6);
        lv_obj_set_style_opa(s_blip[i], o, 0);
        lv_obj_set_style_opa(s_tag[i], o, 0);
        lv_label_set_text_fmt(s_tag[i], i ? "MN %02d" : "HR %02d", i ? tm.tm_min : tm.tm_hour);
        // tag on the side away from the centre line
        bool right = sinf(s_blip_ang[i] * DEG) >= 0;
        lv_obj_set_pos(s_tag[i], (int32_t)x + (right ? 10 : -64), (int32_t)y - 22);
    }
    s_prev_sweep = sweep;

    for (int k = 0; k <= TRAIL; k++) {
        float x, y;
        polar(sweep - k * TRAIL_DEG, R - 2, &x, &y);
        s_pts[k][1] = (lv_point_precise_t){x, y};
        lv_line_set_points(s_sweep[k], s_pts[k], 2);
    }
}

void radar_build(lv_obj_t *screen)
{
    s_scr = screen;
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);

    s_box = lv_obj_create(screen);
    lv_obj_remove_style_all(s_box);
    lv_obj_set_size(s_box, 2 * (R + PAD), 2 * (R + PAD));
    lv_obj_set_pos(s_box, CX - R - PAD, CY - R - PAD);
    lv_obj_remove_flag(s_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_box, LV_OBJ_FLAG_EVENT_BUBBLE);

    build_static();
    build_targets();
    build_sweep();

    s_time = label(screen, glass_font(48), G_BRIGHT);
    lv_obj_align(s_time, LV_ALIGN_TOP_MID, 0, CY + R + 14);
    lv_label_set_text(s_time, "--:--:--");
    s_info = label(screen, glass_font(18), G_MID);
    lv_obj_align(s_info, LV_ALIGN_TOP_MID, 0, CY + R + 70);
    lv_label_set_text(s_info, "");

    lv_timer_create(frame, FRAME_MS, NULL);
}

void radar_set_text(const char *time_hms, const char *info_line)
{
    lv_label_set_text(s_time, time_hms);
    lv_label_set_text(s_info, info_line);
}
