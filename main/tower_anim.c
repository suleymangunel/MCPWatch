// Wardenclyffe background animation, driven by the watch's real message state.
// Everything is drawn with a few small LVGL objects on the bottom layer (lines, arcs,
// dots), so only the areas that change are redrawn. Geometry measured on the
// blueprint (wtower2.png fitted to 502 px height: x0 74, scale 0.33355).
#include "tower_anim.h"

#include <math.h>
#include <time.h>

#include "esp_random.h"
#include "mcp_server.h"
#include "buddy.h"
#include "cli_status.h"
#include "queue_client.h"
#include "settings.h"
#include "ui_ask.h"
#include "ui_walkie.h"
#include "wifi_mgr.h"

#define TICK_MS 50

// dome: a sphere cut flat underneath (centre at the equator), the ladder, the ground
#define DCX     204.1f
#define DCY     157.4f
#define DR      66.4f
#define DBOT    185.8f
#define LADDER  193.1f
#define GROUND  465.0f
#define BOLT_X0 150.0f   // the bolt comes down from the sky (inside the round top corners)
#define BOLT_Y0 14.0f

#define C_LINE  0xd8f0ff  // light blue (the blueprint's lines, brighter)
#define C_RED   0xff5a48  // "your turn" / the charge
#define C_BLUE  0x7cc8ff  // the tower charging itself while idle
#define EVENING_FROM 18   // stars and far-off sheet lightning from 18:00 ...
#define EVENING_TO   6    // ... to 06:00
#define N_STAR  8
#define BEACON_S 15      // idle beacon ring every 15 s
#define CHARGE_MS 20000  // the tower charges itself every 20 s
// 5. scan band: a soft band of light moves down the blueprint under the dome, lighting
// its lines up (as if someone looked the plan over with a lamp). It shows a strip of a
// pre-lit copy of the background (face_bg_lit565.c) through a few stacked clip boxes
// of falling opacity (a soft edge). 6 s down, then 8 s rest.
#define SCAN_Y0   190.0f
#define SCAN_Y1   470.0f
#define SCAN_MS   6000
#define SCAN_REST 8000
#define N_SCAN    5

#define N_DOME  48
#define N_BOLT  33
#define N_SPARK 5
#define N_RING  4
#define N_DOT   4

static bool (*s_visible)(void);
static bool s_shown;
static lv_obj_t *s_dome, *s_bolt, *s_bolt_glow, *s_spark[N_SPARK], *s_ring[N_RING], *s_dot[N_DOT];
static lv_point_precise_t s_dome_pts[N_DOME + 1], s_bolt_pts[N_BOLT], s_spark_pts[N_SPARK][3];
static uint32_t s_t;              // ms
static int s_seq;                 // running sequence: 0 none, 1 message in, 2 reply sent
static tower_anim_mode_t s_mode, s_mode_drawn;
static lv_timer_t *s_timer;
static uint32_t s_dt = TICK_MS;   // ms per tick in the current mode
static uint32_t s_seq_t;          // ms since the sequence started
static bool s_prev_in, s_prev_replied;
// idle life: a beacon ring every 15 s (two on the hour), static sparks now and
// then, the tower charging itself (a blue dot climbs, the dome flares); evenings: stars
// and a far-off flash of sheet lightning
static lv_obj_t *s_star[N_STAR], *s_flash;
static const int16_t STAR_XY[N_STAR][2] = {{62, 70}, {90, 98}, {46, 112}, {136, 86},
                                           {272, 86}, {330, 64}, {354, 94}, {318, 108}};
static long s_last_min = -1;
static int32_t s_beacon_t = -1;    // ms since the minute beacon started, -1 none
static int s_beacon_n;             // rings in this beacon (2 on the hour)
static uint32_t s_next_spark, s_next_charge, s_next_flash;
static int32_t s_charge_t = -1;    // ms since the charge started climbing
static int32_t s_flash_t = -1;
static lv_obj_t *s_scan[N_SCAN], *s_scan_img[N_SCAN];
static const int8_t SCAN_OFF[N_SCAN] = {-17, -9, 0, 9, 17};    // strip centres around the band
static const uint8_t SCAN_H[N_SCAN] = {8, 8, 10, 8, 8};
static const lv_opa_t SCAN_OPA[N_SCAN] = {45, 120, 255, 120, 45};
static int32_t s_scan_t;           // ms within the scan cycle

static float frand(float a, float b) { return a + (b - a) * (esp_random() % 10000) / 10000.0f; }

static lv_obj_t *line(lv_obj_t *layer, int w, uint32_t col)
{
    lv_obj_t *l = lv_line_create(layer);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(col), 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    return l;
}

static void hide(lv_obj_t *o) { if (!lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); }
static void show(lv_obj_t *o) { if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); }

static void set_opa_line(lv_obj_t *o, float a, uint32_t col)
{
    lv_opa_t v = (lv_opa_t)(a < 0 ? 0 : a > 1 ? 255 : a * 255);
    if (lv_obj_get_style_line_opa(o, 0) != v) lv_obj_set_style_line_opa(o, v, 0);
    lv_color_t c = lv_color_hex(col);
    if (!lv_color_eq(lv_obj_get_style_line_color(o, 0), c)) lv_obj_set_style_line_color(o, c, 0);
}

/* ---------- parts ---------- */

static void dome(float a, uint32_t col)
{
    if (a <= 0.02f) { hide(s_dome); return; }
    set_opa_line(s_dome, a, col);
    show(s_dome);
}

static void ring(int i, float r_add, float a, bool full)
{
    lv_obj_t *o = s_ring[i];
    if (a <= 0.02f || r_add <= 0) { hide(o); return; }
    int r = (int)(DR + r_add);
    lv_obj_set_size(o, 2 * r, 2 * r);
    lv_obj_set_pos(o, (int)(DCX - r), (int)(DCY - r));
    lv_arc_set_bg_angles(o, full ? 0 : 180, 360);
    lv_obj_set_style_arc_opa(o, (lv_opa_t)(a * 255), LV_PART_MAIN);
    show(o);
}

static void dot_c(int i, float y, float a, uint32_t col)
{
    lv_obj_t *o = s_dot[i];
    if (a <= 0.02f) { hide(o); return; }
    lv_color_t c = lv_color_hex(col);
    if (!lv_color_eq(lv_obj_get_style_bg_color(o, 0), c)) lv_obj_set_style_bg_color(o, c, 0);
    lv_obj_set_pos(o, (int)(LADDER - 3), (int)(y - 3));
    lv_obj_set_style_bg_opa(o, (lv_opa_t)(a * 255), 0);
    show(o);
}
static void dot(int i, float y, float a) { dot_c(i, y, a, C_RED); }

static void new_bolt(void)
{
    // midpoint displacement from the sky to the top of the dome
    float tx = DCX - DR * 0.25f, ty = DCY - DR + 3;
    float px[N_BOLT], py[N_BOLT];
    px[0] = BOLT_X0; py[0] = BOLT_Y0; px[N_BOLT - 1] = tx; py[N_BOLT - 1] = ty;
    for (int step = (N_BOLT - 1) / 2; step >= 1; step /= 2) {
        for (int i = step; i < N_BOLT - 1; i += 2 * step) {
            float ax = px[i - step], ay = py[i - step], bx = px[i + step], by = py[i + step];
            float len = sqrtf((bx - ax) * (bx - ax) + (by - ay) * (by - ay)) + 1e-3f;
            float off = frand(-1, 1) * len * 0.3f;
            px[i] = (ax + bx) / 2 + off * (by - ay) / len;
            py[i] = (ay + by) / 2 - off * (bx - ax) / len;
        }
    }
    for (int i = 0; i < N_BOLT; i++) s_bolt_pts[i] = (lv_point_precise_t){(int32_t)px[i], (int32_t)py[i]};
    lv_line_set_points(s_bolt, s_bolt_pts, N_BOLT);
    lv_line_set_points(s_bolt_glow, s_bolt_pts, N_BOLT);
}

static void sparks(int n, float len, float a)
{
    for (int i = 0; i < N_SPARK; i++) {
        if (i >= n || a <= 0.02f) { hide(s_spark[i]); continue; }
        float ang = frand(1.05f * (float)M_PI, 1.95f * (float)M_PI);
        float x = DCX + DR * cosf(ang), y = DCY + DR * sinf(ang);
        float ex = x + len * cosf(ang), ey = y + len * sinf(ang);
        s_spark_pts[i][0] = (lv_point_precise_t){(int32_t)x, (int32_t)y};
        s_spark_pts[i][1] = (lv_point_precise_t){(int32_t)((x + ex) / 2 + frand(-3, 3)), (int32_t)((y + ey) / 2 + frand(-3, 3))};
        s_spark_pts[i][2] = (lv_point_precise_t){(int32_t)ex, (int32_t)ey};
        lv_line_set_points(s_spark[i], s_spark_pts[i], 3);
        set_opa_line(s_spark[i], a, C_LINE);
        show(s_spark[i]);
    }
}

static void clear_moving(void)
{
    for (int i = 0; i < N_RING; i++) hide(s_ring[i]);
    for (int i = 0; i < N_DOT; i++) hide(s_dot[i]);
    hide(s_bolt); hide(s_bolt_glow);
}

static void stars(bool on);
static void scan_band(bool on);

static void show_all(bool on)
{
    if (on == s_shown) return;
    s_shown = on;
    if (!on) {
        clear_moving();
        sparks(0, 0, 0);
        hide(s_dome);
        stars(false);
        hide(s_flash);
        scan_band(false);
        s_flash_t = s_charge_t = s_beacon_t = -1;
    }
}

/* ---------- evening sky: twinkling stars, a far-off flash now and then ---------- */

static bool evening(void)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    return t > 1700000000 && (tm.tm_hour >= EVENING_FROM || tm.tm_hour < EVENING_TO);  // clock set
}

static void stars(bool on)
{
    static uint32_t n;
    if (++n % 4 && on) return;                        // twinkle every 200 ms: little redraw
    for (int i = 0; i < N_STAR; i++) {
        if (!on) { hide(s_star[i]); continue; }
        float a = 0.25f + 0.35f * (0.5f + 0.5f * sinf(s_t / 900.0f + i * 1.7f)) * (0.6f + 0.4f * sinf(s_t / 2300.0f + i));
        lv_obj_set_style_bg_opa(s_star[i], (lv_opa_t)(a * 255), 0);
        show(s_star[i]);
    }
}

/* ---------- the scan band ---------- */

static void scan_band(bool on)
{
    float y = -1;
    if (on) {
        if (s_scan_t < SCAN_MS) y = SCAN_Y0 + (SCAN_Y1 - SCAN_Y0) * s_scan_t / SCAN_MS;
        s_scan_t = (s_scan_t + TICK_MS) % (SCAN_MS + SCAN_REST);
    } else {
        s_scan_t = 0;
    }
    for (int i = 0; i < N_SCAN; i++) {
        if (y < 0) { hide(s_scan[i]); continue; }
        int top = (int)(y + SCAN_OFF[i] - SCAN_H[i] / 2);
        lv_obj_set_pos(s_scan[i], 0, top);
        lv_obj_set_pos(s_scan_img[i], 0, -top);       // the lit picture stays in place behind the box
        show(s_scan[i]);
    }
}

/* ---------- idle life ---------- */

static void idle(void)
{
    time_t now = time(NULL);
    long slot = now / BEACON_S;
    if (s_last_min < 0) s_last_min = slot;
    if (slot != s_last_min) {                         // 1. the beacon, every BEACON_S seconds
        s_last_min = slot;
        struct tm tm;
        localtime_r(&now, &tm);
        s_beacon_t = 0;
        s_beacon_n = (tm.tm_min == 0 && tm.tm_sec < BEACON_S) ? 2 : 1;  // two rings on the hour
    }
    float glow = 0.35f + 0.1f * sinf((s_t % 2000) / 2000.0f * 2 * (float)M_PI);
    for (int k = 0; k < N_RING; k++) hide(s_ring[k]);
    if (s_beacon_t >= 0) {
        for (int k = 0; k < s_beacon_n; k++) {
            float r = (s_beacon_t - k * 450) * 0.07f;  // 70 px/s, the second ring 0.45 s later
            ring(k, r, 0.5f - r / 260, false);
        }
        s_beacon_t += TICK_MS;
        if (s_beacon_t > 2600) s_beacon_t = -1;
    }
    if (s_t >= s_next_spark) {                        // 2. a static spark now and then (flickers ~0.3 s)
        uint32_t k = (s_t - s_next_spark) / TICK_MS;
        if (k == 0 || k == 2 || k == 4) sparks(2, 10, 0.95f);   // re-drawn: the spark jumps
        else if (k == 1 || k == 3) sparks(0, 0, 0);
        if (k >= 5) { sparks(0, 0, 0); s_next_spark = s_t + 3000 + esp_random() % 4000; }
    }
    if (s_charge_t < 0 && s_t >= s_next_charge) s_charge_t = 0;   // 3. the tower charges itself
    for (int k = 0; k < N_DOT; k++) hide(s_dot[k]);
    if (s_charge_t >= 0) {
        float u = s_charge_t / 3000.0f;               // 3 s up the ladder
        if (u <= 1) {
            for (int k = 0; k < 3; k++) dot_c(k, GROUND + (DBOT - GROUND) * u + k * 6, 0.55f - k * 0.17f, C_BLUE);
        } else {
            glow = 0.75f - (u - 1) * 2.0f;             // the dome flares when it arrives
        }
        s_charge_t += TICK_MS;
        if (u > 1.25f) { s_charge_t = -1; s_next_charge = s_t + CHARGE_MS - 3750; }
    }
    dome(glow, C_LINE);
    scan_band(true);                                  // 5. the light band over the plan
    if (evening() && s_flash_t < 0 && s_t >= s_next_flash) s_flash_t = 0;   // 4. sheet lightning (evenings)
    if (s_flash_t >= 0) {
        int f = s_flash_t / TICK_MS;
        bool lit = f == 0 || f == 1 || f == 4;          // flicker: on, on, off, off, on
        lv_obj_set_style_bg_opa(s_flash, lit ? 46 : 0, 0);
        if (lit) show(s_flash); else hide(s_flash);
        s_flash_t += TICK_MS;
        if (f > 6) { s_flash_t = -1; hide(s_flash); s_next_flash = s_t + 40000 + esp_random() % 50000; }
    }
}

/* ---------- the states ---------- */

static void seq_message_in(uint32_t t)   // ~1.7 s
{
    int f = t / TICK_MS;
    if (f == 0) new_bolt();
    if (f < 6) {
        float a = (f % 2 == 0) ? 1.0f : 0.55f;
        set_opa_line(s_bolt, a, 0xffffff); set_opa_line(s_bolt_glow, a * 0.35f, C_LINE);
        show(s_bolt); show(s_bolt_glow);
    } else { hide(s_bolt); hide(s_bolt_glow); }
    dome(f < 10 ? 0.95f : 0.5f, C_LINE);
    for (int k = 0; k < 3; k++) {
        float r = (f - 4 - k * 6) * 6.0f;
        ring(k, r, 0.9f - r / 140, true);
    }
    hide(s_ring[3]);
    float u = (f - 6) / 26.0f;                       // the charge runs down to the ground
    for (int k = 0; k < N_DOT; k++) dot(k, DBOT + (GROUND - DBOT) * u - k * 7, (u >= 0 && u <= 1) ? 1.0f - k * 0.22f : 0);
    sparks(f < 4 ? 5 : 0, 9, 0.9f);
    if (f >= 34) s_seq = 0;
}

static void seq_reply(uint32_t t)        // ~1.8 s
{
    int f = t / TICK_MS;
    hide(s_bolt); hide(s_bolt_glow);
    float u = f / 14.0f;                             // the charge climbs up the tower
    for (int k = 0; k < N_DOT; k++) dot(k, GROUND + (DBOT - GROUND) * u + k * 7, u <= 1 ? 1.0f - k * 0.22f : 0);
    dome(f >= 12 && f < 20 ? 0.95f : 0.5f, C_LINE);
    for (int k = 0; k < N_RING; k++) {
        float r = (f - 14 - k * 5) * 7.0f;
        ring(k, r, 0.95f - r / 150, false);
    }
    sparks(f >= 14 && f < 18 ? 5 : 0, 11, 1.0f);
    if (f >= 36) s_seq = 0;
}

static void tick(lv_timer_t *tm)
{
    (void)tm;
    bool vis = s_visible ? s_visible() : true;
    show_all(vis);
    if (!vis) return;
    if (s_mode != s_mode_drawn) {                     // Settings > Animations changed: start clean
        s_mode_drawn = s_mode;
        clear_moving();
        sparks(0, 0, 0);
        scan_band(false);
        stars(false);
        hide(s_flash);
        s_seq = 0;
        s_beacon_t = s_charge_t = s_flash_t = -1;
    }
    s_t += s_dt;
    if (s_mode == TOWER_ANIM_FULL) stars(evening());  // evening sky, in every state

    bool in = queue_incoming() || ui_ask_active() || buddy_prompt_waiting() || cli_waiting();  // something waits for you
    bool replied = queue_replied();
    if (s_mode != TOWER_ANIM_OFF) {                   // OFF: no lightning / climbing charge
        if (in && !s_prev_in) { s_seq = 1; s_seq_t = 0; }
        if (replied && !s_prev_replied) { s_seq = 2; s_seq_t = 0; }
    }
    s_prev_in = in; s_prev_replied = replied;

    if (s_seq) {
        s_seq_t += s_dt;
        if (s_seq == 1) seq_message_in(s_seq_t);
        else seq_reply(s_seq_t);
        return;
    }
    float ph = (s_t % 2000) / 2000.0f;
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    // NO LINK only for a real connection problem: the last attempt failed, or Wi-Fi
    // should be up (Settings has it on, or a message check is running) and is not.
    // Wi-Fi switched off on purpose to save the battery (between checks) is idle.
    bool expected = settings_get_wifi() || queue_busy();
    bool no_link = st.state == WIFI_MGR_FAILED ||
                   (expected && st.state != WIFI_MGR_CONNECTED && st.state != WIFI_MGR_CONNECTING);
    bool working = queue_checking() || buddy_session_running() || cli_working();  // checking, or Claude at work
    bool idle_now = !ui_walkie_active() && !in && !working && !no_link;
    if (!idle_now) {  // the idle life stops (and starts over) when anything else shows
        clear_moving();
        s_beacon_t = s_charge_t = -1;
        scan_band(false);
    }
    if (s_mode == TOWER_ANIM_OFF) {                   // nothing moves: the dome's colour tells the state
        dome(ui_walkie_active() ? 0.55f : in ? 0.9f : working ? 0.55f : no_link ? 0.12f : 0.35f,
             in ? C_RED : C_LINE);
        hide(s_flash);
        return;
    }
    if (ui_walkie_active()) {                         // LIVE LISTEN: rings stream out
        dome(0.55f, C_LINE);
        for (int k = 0; k < N_RING; k++) {
            float r = fmodf(s_t * 0.08f + k * 35, 140);
            ring(k, r + 1, 0.75f - r / 190, false);
        }
        sparks(0, 0, 0);
    } else if (in) {                                  // AWAIT REPLY: the dome pulses red
        dome(0.45f + 0.5f * fabsf(sinf(ph * 2 * (float)M_PI)), C_RED);
        sparks(0, 0, 0);
    } else if (working) {                             // CHECKING / WORKING: sparks crackle on the dome
        dome(0.45f, C_LINE);
        sparks((s_t / TICK_MS) % 3 ? 2 : 4, 6 + (s_t / TICK_MS) % 4, 0.9f);
    } else if (no_link) {
        dome(0.12f, C_LINE);                          // NO LINK: dark, now and then a weak spark
        sparks((s_t / TICK_MS) % 18 < 2 ? 1 : 0, 5, 0.5f);
    } else if (s_mode == TOWER_ANIM_REDUCED) {        // IDLE, reduced: a still glow
        dome(0.35f, C_LINE);
        sparks(0, 0, 0);
    } else {                                          // IDLE: a soft glow and some life
        idle();
        return;
    }
    hide(s_flash);
}

void tower_anim_init(lv_obj_t *layer, bool (*visible)(void))
{
    s_visible = visible;
    // dome outline: over the top and on below the equator down to the flat bottom
    float cut = asinf((DBOT - DCY) / DR);
    for (int k = 0; k < N_DOME; k++) {
        float phi = -cut + ((float)M_PI + 2 * cut) * k / (N_DOME - 1);
        s_dome_pts[k] = (lv_point_precise_t){(int32_t)(DCX + DR * cosf(phi)), (int32_t)(DCY - DR * sinf(phi))};
    }
    s_dome_pts[N_DOME] = s_dome_pts[0];               // the flat bottom edge
    s_dome = line(layer, 2, C_LINE);
    lv_line_set_points(s_dome, s_dome_pts, N_DOME + 1);
    for (int i = 0; i < N_RING; i++) {
        lv_obj_t *a = lv_arc_create(layer);
        lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_arc_width(a, 2, LV_PART_MAIN);
        lv_obj_set_style_arc_color(a, lv_color_hex(C_LINE), LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
        lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
        lv_obj_set_style_pad_all(a, 0, LV_PART_KNOB);
        lv_obj_set_style_pad_all(a, 0, 0);
        lv_obj_add_flag(a, LV_OBJ_FLAG_HIDDEN);
        s_ring[i] = a;
    }
    for (int i = 0; i < N_SPARK; i++) s_spark[i] = line(layer, 2, C_LINE);
    s_bolt_glow = line(layer, 5, C_LINE);
    s_bolt = line(layer, 2, 0xffffff);
    for (int i = 0; i < N_DOT; i++) {
        lv_obj_t *d = lv_obj_create(layer);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 6, 6);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(C_RED), 0);
        lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN);
        s_dot[i] = d;
    }
    for (int i = 0; i < N_STAR; i++) {               // evening stars (behind everything else)
        lv_obj_t *st = lv_obj_create(layer);
        lv_obj_remove_style_all(st);
        int sz = i % 3 == 0 ? 3 : 2;
        lv_obj_set_size(st, sz, sz);
        lv_obj_set_pos(st, STAR_XY[i][0], STAR_XY[i][1]);
        lv_obj_set_style_radius(st, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(st, lv_color_hex(0xeaf6ff), 0);
        lv_obj_remove_flag(st, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(st, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_to_index(st, 1);                  // just above the picture
        s_star[i] = st;
    }
    s_flash = lv_obj_create(layer);                   // far-off sheet lightning, low on the left
    lv_obj_remove_style_all(s_flash);
    lv_obj_set_size(s_flash, 120, 60);
    lv_obj_set_pos(s_flash, 6, 360);
    lv_obj_set_style_radius(s_flash, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_flash, lv_color_hex(0xbfe4ff), 0);
    lv_obj_remove_flag(s_flash, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_to_index(s_flash, 1);
    extern const lv_image_dsc_t face_bg_lit;
    for (int i = N_SCAN - 1; i >= 0; i--) {           // clip boxes for the scan band
        lv_obj_t *b = lv_obj_create(layer);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 410, SCAN_H[i]);
        lv_obj_set_style_opa(b, SCAN_OPA[i], 0);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *im = lv_image_create(b);
        lv_image_set_src(im, &face_bg_lit);
        lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_to_index(b, 1);                   // just above the picture, under everything else
        s_scan[i] = b; s_scan_img[i] = im;
    }
    s_next_spark = 3000; s_next_charge = 8000; s_next_flash = 15000;
    s_timer = lv_timer_create(tick, TICK_MS, NULL);
    tower_anim_set_mode((tower_anim_mode_t)settings_get_i32("anim", TOWER_ANIM_FULL));
}

void tower_anim_set_mode(tower_anim_mode_t m)
{
    if (m > TOWER_ANIM_OFF) m = TOWER_ANIM_FULL;
    s_mode = m;
    s_dt = m == TOWER_ANIM_FULL ? TICK_MS : m == TOWER_ANIM_REDUCED ? 2 * TICK_MS : 10 * TICK_MS;
    if (s_timer) lv_timer_set_period(s_timer, s_dt);
}
