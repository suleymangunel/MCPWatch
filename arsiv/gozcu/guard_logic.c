#include "guard_logic.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define HITS_TO_START   2      // 2 samples (~1 s) over the threshold
#define BASE_ALPHA      0.01f  // adaptive baseline, only while quiet
#define M_THR_FACTOR    1.8f   // uncalibrated motion threshold = 1.8 x baseline (smoothed score)
#define M_THR_SIGMAS    5.0f   // calibrated: mean + 5 sigma
#define S_THR_DB        12.0f  // sound threshold = baseline + 12 dB
#define S_FLOOR_DB      -62.0f // never treat quieter sounds as activity

void gl_init(gl_state_t *g)
{
    memset(g, 0, sizeof(*g));
    g->m_base = 0;   // learned from the first samples
    g->s_base = -70;
    g->open_ev[0] = g->open_ev[1] = -1;
    g->use_m = g->use_s = true;
}

void gl_calibrate_motion(gl_state_t *g, float mm, float ms)
{
    g->m_base = mm;
    float t = mm + M_THR_SIGMAS * ms;
    g->m_thr = t > mm * 1.5f ? t : mm * 1.5f;
    g->m_cal = true;
}

void gl_calibrate_sound(gl_state_t *g, float sm)
{
    g->s_base = sm;
    g->s_thr = sm + S_THR_DB;
    if (g->s_thr < S_FLOOR_DB) g->s_thr = S_FLOOR_DB;
    g->s_cal = true;
}

void gl_use(gl_state_t *g, bool motion, bool sound)
{
    g->use_m = motion;
    g->use_s = sound;
    if (!motion) { g->m_active = false; g->m_hits = 0; }
    if (!sound) { g->s_active = false; g->s_hits = 0; }
}

float gl_motion_thr_from_walk(float q, float sd, float w)
{
    // measured at home: still ~8.5 +- 3.4, moving ~16 (2 s average) -> 4 sigma was too strict
    if (w < q * 1.4f || w < q + 2.5f * sd) return -1;  // walking not distinguishable
    float t = q + 0.5f * (w - q);                       // half way between still and moving
    float lo = q + 2.0f * sd;
    return t > lo ? t : lo;
}

void gl_set_motion_thr(gl_state_t *g, float thr) { g->m_thr = thr; }

static int cmp_f(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

void gl_robust(float *v, int n, float *median, float *sigma)
{
    if (n <= 0) { *median = 0; *sigma = 0; return; }
    qsort(v, n, sizeof(float), cmp_f);
    float med = n & 1 ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
    for (int i = 0; i < n; i++) v[i] = fabsf(v[i] - med);
    qsort(v, n, sizeof(float), cmp_f);
    float mad = n & 1 ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
    *median = med;
    *sigma = 1.4826f * mad;
}

float gl_motion_thr_fallback(float q, float sd)
{
    float a = q * M_THR_FACTOR, b = q + 3.0f * sd;
    return a > b ? a : b;
}

static uint8_t strength(float v, float base, float thr)
{
    float span = thr - base;
    if (span <= 0) span = 1;
    float s = (v - base) / (span * 3.0f) * 100.0f;  // 3x the margin = 100
    return (uint8_t)(s < 1 ? 1 : s > 100 ? 100 : s);
}

static void minute_mark(gl_state_t *g, int64_t now, gl_kind_t k, uint8_t s)
{
    uint32_t m = (uint32_t)(now / 60);
    int i = m % GL_MINUTES;
    if (g->min_stamp[i] != m) {
        g->min_stamp[i] = m;
        g->min_motion[i] = g->min_sound[i] = 0;
    }
    uint8_t *slot = k == GL_MOTION ? &g->min_motion[i] : &g->min_sound[i];
    if (s > *slot) *slot = s;
}

static bool event_update(gl_state_t *g, int64_t now, gl_kind_t k, uint8_t s)
{
    int o = g->open_ev[k];
    if (o >= 0 && now - g->ev[o].end <= GL_EVENT_GAP_S) {
        g->ev[o].end = now;
        if (s > g->ev[o].peak) g->ev[o].peak = s;
        return false;
    }
    int i = g->ev_head;
    g->ev[i] = (gl_event_t){now, now, (uint8_t)k, s};
    g->open_ev[k] = i;
    g->ev_head = (g->ev_head + 1) % GL_MAX_EVENTS;
    if (g->ev_count < GL_MAX_EVENTS) g->ev_count++;
    // an overwritten slot may have been the other kind's open event
    gl_kind_t other = k == GL_MOTION ? GL_SOUND : GL_MOTION;
    if (g->open_ev[other] == i) g->open_ev[other] = -1;
    return true;
}

int gl_feed(gl_state_t *g, int64_t now, float m, float sdb)
{
    int started = 0;
    g->m_now = m;
    g->s_now = sdb;

    // adaptive baselines (only from quiet samples, so activity does not raise them)
    if (g->use_m && g->m_base <= 0) g->m_base = m;
    // baseline follows quiet levels: falls quickly, rises only very slowly
    // (measured: walking under the threshold pulled it up 235 -> 259)
    if (g->use_m && !g->m_cal) g->m_base += (m < g->m_base ? 0.05f : 0.002f) * (m - g->m_base);
    if (!g->m_cal) g->m_thr = g->m_base * M_THR_FACTOR;
    // uncalibrated: also follow a steady louder room (fan, charger hum) slowly,
    // otherwise a room above the first threshold stays "active" forever
    if (g->use_s && !g->s_cal) g->s_base += (sdb < g->s_base ? 0.05f : 0.004f) * (sdb - g->s_base);
    else if (g->use_s && !g->s_active && sdb < g->s_thr) g->s_base += BASE_ALPHA * (sdb - g->s_base);
    if (!g->s_cal) {
        g->s_thr = g->s_base + S_THR_DB;
        if (g->s_thr < S_FLOOR_DB) g->s_thr = S_FLOOR_DB;
    }

    // motion
    if (!g->use_m) {
        // switched off: no detection
    } else if (m > g->m_thr) {
        if (++g->m_hits >= HITS_TO_START) {
            uint8_t s = strength(m, g->m_base, g->m_thr);
            if (!g->m_active && event_update(g, now, GL_MOTION, s)) started |= 1 << GL_MOTION;
            else event_update(g, now, GL_MOTION, s);
            g->m_active = true;
            minute_mark(g, now, GL_MOTION, s);
        }
    } else {
        g->m_hits = 0;
        g->m_active = false;
    }
    // sound
    if (!g->use_s) {
        // switched off: no detection
    } else if (sdb > g->s_thr) {
        if (++g->s_hits >= HITS_TO_START) {
            uint8_t s = strength(sdb, g->s_base, g->s_thr);
            if (!g->s_active && event_update(g, now, GL_SOUND, s)) started |= 1 << GL_SOUND;
            else event_update(g, now, GL_SOUND, s);
            g->s_active = true;
            minute_mark(g, now, GL_SOUND, s);
        }
    } else {
        g->s_hits = 0;
        g->s_active = false;
    }
    return started;
}

gl_summary_t gl_summary(const gl_state_t *g, int64_t now, int minutes)
{
    gl_summary_t r = {0};
    if (minutes < 1) minutes = 1;
    if (minutes > GL_MINUTES) minutes = GL_MINUTES;
    r.minutes = minutes;
    uint32_t cur = (uint32_t)(now / 60);
    for (int d = 0; d < minutes; d++) {
        uint32_t m = cur - d;
        int i = m % GL_MINUTES;
        if (g->min_stamp[i] != m) continue;
        if (g->min_motion[i]) r.motion_minutes++;
        if (g->min_sound[i]) r.sound_minutes++;
    }
    for (int k = 0; k < g->ev_count; k++) {
        const gl_event_t *e = &g->ev[(g->ev_head - 1 - k + GL_MAX_EVENTS) % GL_MAX_EVENTS];
        if (e->kind == GL_MOTION && e->end > r.last_motion) r.last_motion = e->end;
        if (e->kind == GL_SOUND && e->end > r.last_sound) r.last_sound = e->end;
        if (e->end >= now - minutes * 60) r.events++;
    }
    r.motion_now = g->m_active;
    r.sound_now = g->s_active;
    return r;
}

int gl_events(const gl_state_t *g, gl_event_t *out, int max)
{
    int n = 0;
    for (int k = 0; k < g->ev_count && n < max; k++) {
        out[n++] = g->ev[(g->ev_head - 1 - k + GL_MAX_EVENTS) % GL_MAX_EVENTS];
    }
    return n;
}
