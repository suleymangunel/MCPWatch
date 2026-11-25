// TEMPORARY: rulers on the screen edges and corner diagonals, to measure the
// visible area of the rounded AMOLED (410 x 502). Shown at start-up; tap -> face.
#include "ruler_screen.h"

#include <stdio.h>

#define W 410
#define H 502

static lv_obj_t *s_scr, *s_next;
static lv_point_precise_t s_pts[400][2];
static int s_n;

static void seg(int x1, int y1, int x2, int y2, uint32_t col, int w)
{
    if (s_n >= 400) return;
    s_pts[s_n][0] = (lv_point_precise_t){x1, y1};
    s_pts[s_n][1] = (lv_point_precise_t){x2, y2};
    lv_obj_t *l = lv_line_create(s_scr);
    lv_line_set_points(l, s_pts[s_n], 2);
    lv_obj_set_style_line_color(l, lv_color_hex(col), 0);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    s_n++;
}

static void num(int x, int y, int v, uint32_t col)
{
    lv_obj_t *t = lv_label_create(s_scr);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(col), 0);
    lv_label_set_text_fmt(t, "%d", v);
    lv_obj_set_pos(t, x, y);
}

static void on_tap(lv_event_t *e)
{
    (void)e;
    lv_screen_load(s_next);
}

void ruler_show(lv_obj_t *next)
{
    s_next = next;
    s_scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_scr, lv_color_black(), 0);
    lv_obj_remove_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_scr, on_tap, LV_EVENT_CLICKED, NULL);

    // top and bottom edges: x
    for (int x = 0; x <= W; x += 10) {
        int big = x % 50 == 0, len = big ? 22 : 10;
        seg(x, 0, x, len, 0xffffff, big ? 2 : 1);
        seg(x, H - 1, x, H - 1 - len, 0xffffff, big ? 2 : 1);
        if (big && x > 0 && x < W) {
            num(x - 8, 24, x, 0xffd60a);
            num(x - 8, H - 42, x, 0xffd60a);
        }
    }
    // left and right edges: y
    for (int y = 0; y <= H; y += 10) {
        int big = y % 50 == 0, len = big ? 22 : 10;
        seg(0, y, len, y, 0xffffff, big ? 2 : 1);
        seg(W - 1, y, W - 1 - len, y, 0xffffff, big ? 2 : 1);
        if (big && y > 0 && y < H) {
            num(26, y - 8, y, 0x64d2ff);
            num(W - 54, y - 8, y, 0x64d2ff);
        }
    }
    // corner diagonals (45 degrees): ticks every 5 px of x, numbers every 10
    for (int d = 0; d <= 80; d += 5) {
        int big = d % 10 == 0, k = big ? 6 : 3;
        uint32_t c = big ? 0xff453a : 0xff9f0a;
        seg(d - k, d + k, d + k, d - k, c, 2);                          // top left
        seg(W - 1 - d - k, d - k, W - 1 - d + k, d + k, c, 2);          // top right
        seg(d - k, H - 1 - d - k, d + k, H - 1 - d + k, c, 2);          // bottom left
        seg(W - 1 - d - k, H - 1 - d + k, W - 1 - d + k, H - 1 - d - k, c, 2);  // bottom right
        if (big && d >= 10) {
            num(d + 8, d - 2, d, 0xff453a);
            num(W - 1 - d - 26, d - 2, d, 0xff453a);
        }
    }
    lv_obj_t *t = lv_label_create(s_scr);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_20, 0);
    lv_label_set_text(t, "RULER\nyellow = x   blue = y\nred = corner diagonal\n(px from the corner)\n\ntap: watch face");
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_obj_center(t);
    lv_screen_load(s_scr);
}
