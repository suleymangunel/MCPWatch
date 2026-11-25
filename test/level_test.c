// cc -O2 -I../main level_test.c ../main/level_math.c -lm -o /tmp/lt && /tmp/lt
#include <math.h>
#include <stdio.h>
#include "level_math.h"
static int fails;
#define D2R (3.14159265f / 180.0f)
static void check(const char *name, float got, float want, float tol)
{
    int ok = fabsf(got - want) <= tol;
    printf("%-46s %8.2f (want %7.2f) %s\n", name, got, want, ok ? "ok" : "<-- FAIL");
    fails += !ok;
}
// gravity "up" vector for a watch tilted so its right side is raised by a deg and top by b deg, face up
static level_vec_t surface(float a, float b)
{
    level_vec_t g = {sinf(a * D2R), sinf(b * D2R), 0};
    g.z = -sqrtf(1 - g.x * g.x - g.y * g.y);  // face up -> z negative (sensor Z away from screen)
    return g;
}
int main(void)
{
    level_reading_t r = level_compute(surface(0, 0), 0, 0, 0);
    check("flat: mode surface", r.mode, LEVEL_SURFACE, 0);
    check("flat: total", r.total, 0, 0.01f);
    r = level_compute(surface(5, 0), 0, 0, 0);
    check("right side up 5 deg: tilt_right", r.tilt_right, 5, 0.1f);
    check("right side up 5 deg: tilt_up", r.tilt_up, 0, 0.1f);
    r = level_compute(surface(0, -3), 0, 0, 0);
    check("top down 3 deg: tilt_up", r.tilt_up, -3, 0.1f);
    r = level_compute(surface(2, 1), 2, 1, 0);
    check("calibrated offsets cancel", r.total, 0, 0.05f);
    level_vec_t face_down = {0.05f, 0, 1};
    r = level_compute(face_down, 0, 0, 0);
    check("face down still surface mode", r.mode, LEVEL_SURFACE, 0);
    level_vec_t edge = {sinf(2 * D2R), cosf(2 * D2R), 0};  // standing on bottom edge, rotated 2 deg
    r = level_compute(edge, 0, 0, 0);
    check("standing, 2 deg off: mode edge", r.mode, LEVEL_EDGE, 0);
    check("standing, 2 deg off: edge", r.edge, 2, 0.1f);
    level_vec_t side = {cosf(1 * D2R), -sinf(1 * D2R), 0};  // standing on left edge (right up), 1 deg off
    r = level_compute(side, 0, 0, 0);
    check("on its side, 1 deg off: edge", r.edge, 91 - 90, 0.1f);
    level_vec_t f = {0, 0, 0}, in = {1, 0, 0};
    for (int i = 0; i < 20; i++) f = level_filter(f, in, 0.2f);
    check("filter converges", f.x, 1, 0.02f);
    // learning: sensor rotated so that sensor -Y is screen right and sensor +X is screen up
    level_map_t m;
    int okm = level_learn_map(0.02f, -0.34f, 0.35f, 0.01f, &m);
    check("learn: accepted", okm, 1, 0);
    check("learn: swap", m.swap_xy, 1, 0);
    check("learn: inv_right", m.inv_right, 1, 0);
    check("learn: inv_up", m.inv_up, 0, 0);
    level_set_map(m);
    level_vec_t g = {0.0f, -sinf(5 * D2R), -cosf(5 * D2R)};  // right edge raised 5 deg in this sensor frame
    r = level_compute(g, 0, 0, 0);
    check("learned map: right edge up -> tilt_right +5", r.tilt_right, 5, 0.1f);
    check("learned map: tilt_up 0", r.tilt_up, 0, 0.1f);
    check("learn: same axis twice rejected", level_learn_map(0.3f, 0.0f, -0.3f, 0.02f, &m), 0, 0);
    level_set_map((level_map_t){0});
    printf(fails ? "FAILED\n" : "ALL PASSED\n");
    return fails;
}
