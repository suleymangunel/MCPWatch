#include "level_math.h"

#include <math.h>

#define RAD2DEG (180.0f / 3.14159265f)

// The accelerometer measures the reaction to gravity, i.e. a vector that
// points UP. Its component along a screen axis is positive when that side of
// the watch is raised.
static level_map_t s_map;

void level_set_map(level_map_t m) { s_map = m; }
level_map_t level_get_map(void) { return s_map; }

bool level_learn_map(float drx, float dry, float dux, float duy, level_map_t *out)
{
    // raising an edge makes the "up" vector gain a component toward that edge
    bool right_on_x = fabsf(drx) > fabsf(dry);
    bool up_on_x = fabsf(dux) > fabsf(duy);
    float r = right_on_x ? drx : dry, u = up_on_x ? dux : duy;
    if (right_on_x == up_on_x) return false;            // both moves on the same axis
    if (fabsf(r) < 0.15f || fabsf(u) < 0.15f) return false;  // less than ~9 degrees
    out->swap_xy = !right_on_x;
    out->inv_right = r < 0;
    out->inv_up = u < 0;
    return true;
}

void level_to_screen(level_vec_t g, float *right, float *up, float *out)
{
    float a = s_map.swap_xy ? g.y : g.x;
    float b = s_map.swap_xy ? g.x : g.y;
    *right = s_map.inv_right ? -a : a;
    *up = s_map.inv_up ? -b : b;
    *out = -g.z;  // sensor Z points away from the screen (verified: face up -> z = -1 g)
}

level_reading_t level_compute(level_vec_t g, float off_right, float off_up, float off_edge)
{
    level_reading_t r = {0};
    float right, up, out;
    level_to_screen(g, &right, &up, &out);
    float in_plane = sqrtf(right * right + up * up);

    if (fabsf(out) >= in_plane) {
        // lying (face up or face down): surface level
        r.mode = LEVEL_SURFACE;
        float n = fabsf(out);
        r.tilt_right = atan2f(right, n) * RAD2DEG - off_right;
        r.tilt_up = atan2f(up, n) * RAD2DEG - off_up;
        r.total = sqrtf(r.tilt_right * r.tilt_right + r.tilt_up * r.tilt_up);
    } else {
        // standing on an edge: angle of "up" inside the screen plane
        r.mode = LEVEL_EDGE;
        float ang = atan2f(right, up) * RAD2DEG;   // 0 = top edge up, 90 = right edge up
        float nearest = roundf(ang / 90.0f) * 90.0f;
        r.edge = ang - nearest - off_edge;
        r.total = fabsf(r.edge);
    }
    return r;
}

level_vec_t level_filter(level_vec_t p, level_vec_t n, float a)
{
    level_vec_t o = {p.x + a * (n.x - p.x), p.y + a * (n.y - p.y), p.z + a * (n.z - p.z)};
    return o;
}
