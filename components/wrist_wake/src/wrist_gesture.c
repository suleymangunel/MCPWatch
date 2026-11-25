#include "wrist_gesture.h"

#include <math.h>
#include <string.h>

#define RING_LEN (WRIST_RAISE_STABLE_MS * WRIST_SAMPLE_HZ / 1000)
#define MS_TO_SAMPLES(ms) ((uint32_t)((ms) * WRIST_SAMPLE_HZ / 1000))

float wrist_gesture_face_up(wrist_accel_t s)
{
    return WRIST_FACE_UP_SIGN * s.az;
}

void wrist_gesture_init(wrist_gesture_detector_t *d, wrist_gesture_t mode, float prev_up)
{
    memset(d, 0, sizeof(*d));
    d->mode = mode;
    d->prev_up = prev_up;
    d->min_up_before = prev_up;
    d->last_peak_n = -100000;
}

static wrist_gesture_result_t feed_raise(wrist_gesture_detector_t *d, wrist_accel_t s)
{
    // The sample leaving the ring is "before the stable window". Only quiet
    // samples (|a| close to 1 g) say something about orientation: a tap on
    // the desk makes single samples look tilted (measured: up 1.06 -> 0.15).
    if (d->ring_count == RING_LEN) {
        wrist_accel_t o = d->ring[d->ring_head];
        float mag = sqrtf(o.ax * o.ax + o.ay * o.ay + o.az * o.az);
        float up_old = wrist_gesture_face_up(o);
        if (fabsf(mag - 1.0f) <= WRIST_RAISE_QUIET_G && up_old < d->min_up_before) {
            d->min_up_before = up_old;
        }
    } else {
        d->ring_count++;
    }
    d->ring[d->ring_head] = s;
    d->ring_head = (d->ring_head + 1) % RING_LEN;

    if (d->ring_count == RING_LEN) {
        float mx = 0, my = 0, mz = 0;
        for (uint32_t i = 0; i < RING_LEN; i++) {
            mx += d->ring[i].ax;
            my += d->ring[i].ay;
            mz += d->ring[i].az;
        }
        mx /= RING_LEN;
        my /= RING_LEN;
        mz /= RING_LEN;
        float dev = 0;
        for (uint32_t i = 0; i < RING_LEN; i++) {
            float e = fmaxf(fabsf(d->ring[i].ax - mx),
                            fmaxf(fabsf(d->ring[i].ay - my), fabsf(d->ring[i].az - mz)));
            if (e > dev) {
                dev = e;
            }
        }
        wrist_accel_t mean = {mx, my, mz};
        d->last_mean_up = wrist_gesture_face_up(mean);
        d->last_dev = dev;

        if (d->last_mean_up >= WRIST_RAISE_UP_MIN && dev <= WRIST_RAISE_STABLE_DEV_G &&
            d->min_up_before <= WRIST_RAISE_FROM_MAX) {
            return WRIST_GESTURE_ACCEPT;
        }
    }
    return d->n >= MS_TO_SAMPLES(WRIST_RAISE_WINDOW_MS) ? WRIST_GESTURE_REJECT : WRIST_GESTURE_PENDING;
}

static wrist_gesture_result_t feed_shake(wrist_gesture_detector_t *d, wrist_accel_t s)
{
    float mag = sqrtf(s.ax * s.ax + s.ay * s.ay + s.az * s.az);
    float dyn = fabsf(mag - 1.0f);
    if (dyn > d->max_dyn) {
        d->max_dyn = dyn;
    }
    // keep a face-up estimate for the next sleep
    d->last_mean_up = wrist_gesture_face_up(s);

    if (d->in_peak) {
        if (dyn < WRIST_SHAKE_RELEASE_G) {
            d->in_peak = false;
        }
    } else if (dyn > WRIST_SHAKE_PEAK_G &&
               (int32_t)d->n - d->last_peak_n >= (int32_t)MS_TO_SAMPLES(WRIST_SHAKE_REFRACTORY_MS)) {
        d->in_peak = true;
        d->last_peak_n = (int32_t)d->n;
        d->peaks++;
        if (d->peaks >= WRIST_SHAKE_PEAKS_NEEDED) {
            return WRIST_GESTURE_ACCEPT;
        }
    }
    return d->n >= MS_TO_SAMPLES(WRIST_SHAKE_WINDOW_MS) ? WRIST_GESTURE_REJECT : WRIST_GESTURE_PENDING;
}

wrist_gesture_result_t wrist_gesture_feed(wrist_gesture_detector_t *d, wrist_accel_t s)
{
    d->n++;
    if (d->mode == WRIST_GESTURE_DOUBLE_SHAKE) {
        return feed_shake(d, s);
    }
    return feed_raise(d, s);
}
