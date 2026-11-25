// wrist_wake: wake gesture detection (pure logic, no hardware access).
// Runs on the ESP after a wake-on-motion interrupt, and on the host for
// unit tests: test/host/gesture_test.c, test/host/replay.c
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WRIST_GESTURE_RAISE = 0,         // raise wrist and look at the watch
    WRIST_GESTURE_DOUBLE_SHAKE = 1,  // two sharp flicks of the wrist
} wrist_gesture_t;

typedef enum {
    WRIST_GESTURE_PENDING = 0,
    WRIST_GESTURE_ACCEPT,
    WRIST_GESTURE_REJECT,
} wrist_gesture_result_t;

typedef struct {
    float ax, ay, az;  // acceleration in g, sensor axes
} wrist_accel_t;

// Sign of the sensor Z axis that points out of the display. On the Waveshare
// ESP32-S3-Touch-AMOLED-2.06 the QMI8658 sits on the back of the PCB, so a
// face-up watch reads az = -1 g (verified). Check on a new board:
// wrist_wake_face_up() must return about +1.0 with the watch lying face up.
#ifndef WRIST_FACE_UP_SIGN
#define WRIST_FACE_UP_SIGN (-1.0f)
#endif

// --- Tuning (measured on a wrist, Waveshare ESP32-S3-Touch-AMOLED-2.06, 2026-11-18).
// Every value can be overridden from the build, e.g. -DWRIST_RAISE_UP_MIN=0.45f
// Double shake is EXPERIMENTAL: accel-only peaks overlap with walking (0.71 g)
// and desk taps (0.98 g); a quick double flick also ends before the ESP boots.
#define WRIST_SAMPLE_HZ          100
// Raise wrist
#ifndef WRIST_RAISE_WINDOW_MS
#define WRIST_RAISE_WINDOW_MS            2500  // give up after this long (1500 cut off raises that started late)
#endif
#ifndef WRIST_RAISE_STABLE_MS
#define WRIST_RAISE_STABLE_MS            300   // must hold still this long at the end
#endif
#ifndef WRIST_RAISE_UP_MIN
#define WRIST_RAISE_UP_MIN               0.50f // face-up component of gravity (60 deg tilt; real looks measured 0.55-0.85)
#endif
#ifndef WRIST_RAISE_QUIET_G
#define WRIST_RAISE_QUIET_G              0.25f // orientation only from samples with | |a| - 1g | below this
#endif
#ifndef WRIST_RAISE_STABLE_DEV_G
#define WRIST_RAISE_STABLE_DEV_G         0.15f // max per-axis wobble while holding still
#endif
#ifndef WRIST_RAISE_FROM_MAX
#define WRIST_RAISE_FROM_MAX             0.45f // must have been below this before (not already face up)
#endif
// Double shake
#ifndef WRIST_SHAKE_WINDOW_MS
#define WRIST_SHAKE_WINDOW_MS            1200
#endif
#ifndef WRIST_SHAKE_PEAK_G
#define WRIST_SHAKE_PEAK_G               0.90f // | |a| - 1g | above this = a flick
#endif
#ifndef WRIST_SHAKE_RELEASE_G
#define WRIST_SHAKE_RELEASE_G            0.40f // must drop below this before the next flick counts
#endif
#ifndef WRIST_SHAKE_REFRACTORY_MS
#define WRIST_SHAKE_REFRACTORY_MS        120
#endif
#ifndef WRIST_SHAKE_PEAKS_NEEDED
#define WRIST_SHAKE_PEAKS_NEEDED         1     // the first flick already woke the chip
#endif

typedef struct {
    wrist_gesture_t mode;
    uint32_t n;            // samples fed so far
    float prev_up;         // face-up value stored before going to sleep
    float min_up_before;   // lowest face-up value seen before the stable window
    // raise: ring buffer of the last WRIST_RAISE_STABLE_MS
    wrist_accel_t ring[WRIST_RAISE_STABLE_MS * WRIST_SAMPLE_HZ / 1000];
    uint32_t ring_count;
    uint32_t ring_head;
    // shake
    uint32_t peaks;
    bool in_peak;
    int32_t last_peak_n;
    // diagnostics
    float last_mean_up;
    float last_dev;
    float max_dyn;
} wrist_gesture_detector_t;

float wrist_gesture_face_up(wrist_accel_t s);
void wrist_gesture_init(wrist_gesture_detector_t *d, wrist_gesture_t mode, float prev_up);
wrist_gesture_result_t wrist_gesture_feed(wrist_gesture_detector_t *d, wrist_accel_t s);

#ifdef __cplusplus
}
#endif
