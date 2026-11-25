// Home guard logic (pure, host-testable: test/guard_test.c).
// Two activity signals - Wi-Fi CSI motion score and sound level (dBFS) - are
// fed every ~0.5 s. The logic keeps an adaptive quiet baseline, raises events,
// and stores one summary byte per minute for the last 24 h.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define GL_MINUTES      1440   // 24 h of per-minute history
#define GL_MAX_EVENTS   64
#define GL_EVENT_GAP_S  30     // activity within 30 s extends the same event

typedef enum { GL_MOTION = 0, GL_SOUND = 1 } gl_kind_t;

typedef struct {
    int64_t start, end;        // epoch seconds
    uint8_t kind;              // gl_kind_t
    uint8_t peak;              // 0..100 strength over the threshold
} gl_event_t;

typedef struct {
    // motion (CSI score, arbitrary units) and sound (dBFS, negative)
    float m_base, m_thr;       // baseline and threshold
    float s_base, s_thr;
    bool m_cal, s_cal;         // each sensor calibrated on its own
    bool use_m, use_s;         // sensors switched on (off = never an event)
    float m_now, s_now;        // last values
    bool m_active, s_active;
    int m_hits, s_hits;        // consecutive samples over threshold
    // history
    uint32_t min_stamp[GL_MINUTES];   // epoch minute stored in the slot
    uint8_t min_motion[GL_MINUTES];   // 0 none, 1..100 strength
    uint8_t min_sound[GL_MINUTES];
    gl_event_t ev[GL_MAX_EVENTS];
    int ev_head, ev_count;
    int open_ev[2];            // index of the event still running per kind, -1
} gl_state_t;

void gl_init(gl_state_t *g);
// Calibration, independent per sensor: quiet levels measured with the room still/silent.
void gl_calibrate_motion(gl_state_t *g, float motion_mean, float motion_std);
void gl_calibrate_sound(gl_state_t *g, float sound_mean_db);
void gl_use(gl_state_t *g, bool motion, bool sound);
// Motion threshold from a quiet-room and a walking measurement.
// Returns the threshold, or -1 if walking was not clearly above the quiet level.
float gl_motion_thr_from_walk(float quiet_mean, float quiet_sd, float walk_mean);
void gl_set_motion_thr(gl_state_t *g, float thr);
// Robust statistics for calibration: median and sigma from the median absolute
// deviation (a few spikes - someone settling down - do not move them). Sorts v.
void gl_robust(float *v, int n, float *median, float *sigma);
// Motion threshold when walking was not distinct: same rule as the auto mode.
float gl_motion_thr_fallback(float quiet_median, float quiet_sigma);
// Feed one sample (~2 per second). Returns a bitmask of kinds that just started.
int gl_feed(gl_state_t *g, int64_t now, float motion_score, float sound_db);

typedef struct {
    int minutes;               // window asked for
    int motion_minutes, sound_minutes;
    int64_t last_motion, last_sound;  // epoch, 0 = none in history
    int events;
    bool motion_now, sound_now;
} gl_summary_t;

gl_summary_t gl_summary(const gl_state_t *g, int64_t now, int minutes);
// Copy up to max recent events, newest first. Returns count.
int gl_events(const gl_state_t *g, gl_event_t *out, int max);
