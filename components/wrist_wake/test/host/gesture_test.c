// Host test for the wake gesture logic with synthetic accelerometer data.
// Build & run:  cc -O2 -I../../include gesture_test.c ../../src/wrist_gesture.c -lm -o /tmp/gt && /tmp/gt
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "wrist_gesture.h"

#define S WRIST_FACE_UP_SIGN
static int fails;

static float noise(float a) { return a * ((float)rand() / RAND_MAX * 2.0f - 1.0f); }

// face-up angle helper: theta=0 -> arm hanging (gravity along -x), theta=90 -> face up
static wrist_accel_t tilt(float deg, float nz)
{
    float r = deg * (float)M_PI / 180.0f;
    wrist_accel_t s = {-cosf(r) + noise(nz), noise(nz), S * sinf(r) + noise(nz)};
    return s;
}

typedef wrist_accel_t (*gen_fn)(int i);

static wrist_gesture_result_t run(const char *name, wrist_gesture_t mode, float prev_up, gen_fn g,
                            int max_n, wrist_gesture_result_t want)
{
    wrist_gesture_detector_t d;
    wrist_gesture_init(&d, mode, prev_up);
    wrist_gesture_result_t r = WRIST_GESTURE_PENDING;
    int i = 0;
    for (; i < max_n && r == WRIST_GESTURE_PENDING; i++) {
        r = wrist_gesture_feed(&d, g(i));
    }
    if (r == WRIST_GESTURE_PENDING) {
        r = WRIST_GESTURE_REJECT;
    }
    const char *rs = r == WRIST_GESTURE_ACCEPT ? "ACCEPT" : "REJECT";
    printf("%-44s %s after %3d ms (up=%.2f dev=%.2f peaks=%u) %s\n", name, rs, i * 10,
           d.last_mean_up, d.last_dev, (unsigned)d.peaks, r == want ? "ok" : "<-- FAIL");
    if (r != want) {
        fails++;
    }
    return r;
}

// 1) arm hanging, raise to face-up over 400 ms, then hold
static wrist_accel_t raise_ok(int i)
{
    float deg = i < 40 ? 90.0f * i / 40 : 90.0f;
    return tilt(deg, i < 40 ? 0.15f : 0.03f);
}
// 2) raise already finished when sampling starts (slow boot), but was hanging before sleep
static wrist_accel_t raise_late(int i) { (void)i; return tilt(80, 0.03f); }
// 3) watch on a desk face up, bumped
static wrist_accel_t desk_bump(int i) { return tilt(90, i < 10 ? 0.4f : 0.01f); }
// 3b) real recording 2026-11-18: flat on desk, tap at ~830 ms makes single samples dip/spike
static wrist_accel_t desk_tap_real(int i)
{
    wrist_accel_t s = {-0.07f, 0.05f, -1.06f};
    if (i == 83) s.az = -1.36f;
    if (i == 84) s.az = -0.15f;   // the dip that fooled v1
    if (i == 85) s.az = -1.60f;
    if (i == 86) s.az = -0.95f;
    return s;
}
// 3c) real recording: stable look at 48 degrees (up 0.67) after hanging arm
static wrist_accel_t raise_tilted(int i)
{
    float deg = i < 40 ? 42.0f * i / 40 : 42.0f;
    return tilt(deg, 0.03f);
}
// 4) walking: arm swinging, never stable face up
static wrist_accel_t walking(int i)
{
    return tilt(20 + 25 * sinf(i * 0.12f), 0.25f);
}
// 5) raise but keeps moving (not looking)
static wrist_accel_t raise_moving(int i)
{
    float deg = i < 40 ? 90.0f * i / 40 : 75 + 15 * sinf(i * 0.5f);
    return tilt(deg, 0.25f);
}
// 6) raise only a little (25 degrees, up 0.42)
static wrist_accel_t raise_half(int i)
{
    float deg = i < 40 ? 25.0f * i / 40 : 25.0f;
    return tilt(deg, 0.03f);
}
// 7) second flick 300 ms after wake
static wrist_accel_t shake_ok(int i)
{
    wrist_accel_t s = tilt(60, 0.05f);
    if (i >= 30 && i < 36) {
        s.ay += 1.8f;
    }
    return s;
}
// 8) single bump only (already over when sampling starts)
static wrist_accel_t shake_none(int i) { (void)i; return tilt(60, 0.1f); }
// 9) mild jostle 0.6 g
static wrist_accel_t shake_mild(int i)
{
    wrist_accel_t s = tilt(60, 0.05f);
    s.ay += 0.6f * sinf(i * 0.6f);
    return s;
}

int main(void)
{
    srand(1);
    run("raise: hanging -> face up -> hold", WRIST_GESTURE_RAISE, 0.0f, raise_ok, 200, WRIST_GESTURE_ACCEPT);
    run("raise: already up at boot, was hanging", WRIST_GESTURE_RAISE, 0.05f, raise_late, 200, WRIST_GESTURE_ACCEPT);
    run("raise: on desk face up, bumped", WRIST_GESTURE_RAISE, 1.0f, desk_bump, 200, WRIST_GESTURE_REJECT);
    run("raise: desk tap (real data, single dip)", WRIST_GESTURE_RAISE, 1.06f, desk_tap_real, 200, WRIST_GESTURE_REJECT);
    run("raise: look at 48 deg tilt (real)", WRIST_GESTURE_RAISE, 0.16f, raise_tilted, 200, WRIST_GESTURE_ACCEPT);
    run("raise: walking arm swing", WRIST_GESTURE_RAISE, 0.1f, walking, 200, WRIST_GESTURE_REJECT);
    run("raise: raised but still moving", WRIST_GESTURE_RAISE, 0.0f, raise_moving, 200, WRIST_GESTURE_REJECT);
    run("raise: only raised 25 degrees", WRIST_GESTURE_RAISE, 0.0f, raise_half, 200, WRIST_GESTURE_REJECT);
    run("shake: second flick after wake", WRIST_GESTURE_DOUBLE_SHAKE, 0.5f, shake_ok, 200, WRIST_GESTURE_ACCEPT);
    run("shake: single bump only", WRIST_GESTURE_DOUBLE_SHAKE, 0.5f, shake_none, 200, WRIST_GESTURE_REJECT);
    run("shake: mild jostle 0.6 g", WRIST_GESTURE_DOUBLE_SHAKE, 0.5f, shake_mild, 200, WRIST_GESTURE_REJECT);
    run("shake mode: raise wrist does not wake", WRIST_GESTURE_DOUBLE_SHAKE, 0.0f, raise_ok, 200, WRIST_GESTURE_REJECT);
    printf("%s (%d failures)\n", fails ? "FAILED" : "ALL PASSED", fails);
    return fails ? 1 : 0;
}
