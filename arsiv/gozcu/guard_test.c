// cc -O2 -I../main guard_test.c ../main/guard_logic.c -lm -o /tmp/gdt && /tmp/gdt
#include <stdio.h>
#include <stdlib.h>
#include "guard_logic.h"
static int fails;
static void check(const char *n, long got, long want) { int ok = got == want; printf("%-52s %6ld %s\n", n, got, ok ? "ok" : "<-- FAIL"); fails += !ok; }
static float noise(float a) { return a * ((float)rand() / RAND_MAX * 2 - 1); }
int main(void)
{
    static gl_state_t g;
    gl_init(&g);
    int64_t t = 1795000000;  // epoch
    // 10 min quiet: motion ~10 +-1, sound ~ -60 dB
    int started = 0;
    for (int i = 0; i < 1200; i++, t++) started |= gl_feed(&g, t, 10 + noise(1), -60 + noise(2));
    check("quiet 10 min: no events", g.ev_count, 0);
    // someone walks: motion 40 for 20 s
    for (int i = 0; i < 40; i++, t++) started = gl_feed(&g, t, 40 + noise(3), -60 + noise(2)) | (i ? started : 0);
    check("walking 20 s: one motion event", g.ev_count, 1);
    check("event kind motion", g.ev[0].kind, GL_MOTION);
    check("event lasted ~19-20 s", (long)(g.ev[0].end - g.ev[0].start) >= 18, 1);
    // short pause 10 s then walk again: same event (gap < 30 s)
    for (int i = 0; i < 10; i++, t++) gl_feed(&g, t, 10, -60);
    for (int i = 0; i < 10; i++, t++) gl_feed(&g, t, 40, -60);
    check("walk again after 10 s: still one event", g.ev_count, 1);
    // 2 min later a door slam: sound -30 dB for 2 s
    for (int i = 0; i < 120; i++, t++) gl_feed(&g, t, 10, -60);
    for (int i = 0; i < 4; i++, t++) gl_feed(&g, t, 10, -30);
    check("door slam: sound event added", g.ev_count, 2);
    // single spike (1 sample) must not count
    gl_feed(&g, t++, 80, -60);
    gl_feed(&g, t++, 10, -60);
    check("single motion spike ignored", g.ev_count, 2);
    gl_summary_t s = gl_summary(&g, t, 60);
    check("summary 60 min: motion minutes 1-2", s.motion_minutes >= 1 && s.motion_minutes <= 2, 1);
    check("summary 60 min: sound minutes 1", s.sound_minutes, 1);
    check("summary: last motion set", s.last_motion > 0, 1);
    check("summary 1 min window: no motion minutes", gl_summary(&g, t, 1).motion_minutes, 0);
    gl_event_t ev[8];
    int n = gl_events(&g, ev, 8);
    check("events newest first: sound", ev[0].kind, GL_SOUND);
    check("events count", n, 2);
    // calibration raises the bar: 25 is quiet if calibrated mean 20 sd 2 -> thr 30
    gl_calibrate_motion(&g, 20, 2);
    gl_calibrate_sound(&g, -55);
    for (int i = 0; i < 30; i++, t++) gl_feed(&g, t, 25, -50);
    check("after calibration 25 / -50 dB: no new events", g.ev_count, 2);
    // uncalibrated louder room (-52 dB hum) must stop being "sound" within minutes
    {
        static gl_state_t h;
        gl_init(&h);
        int64_t u = 1795100000;
        for (int i = 0; i < 1200; i++, u++) gl_feed(&h, u, 10, -52 + noise(1));  // 10 min
        check("steady -52 dB room: not active after 10 min", h.s_active, 0);
        int n0 = h.ev_count;
        for (int i = 0; i < 6; i++, u++) gl_feed(&h, u, 10, -30);
        check("then a -30 dB bang is a new event", h.ev_count, n0 + 1);
    }
    // robust stats: today's failed calibration had settling spikes in the still phases
    {
        float v[72];
        for (int i = 0; i < 72; i++) v[i] = 9 + noise(1.5f);
        v[0] = 150; v[1] = 120; v[2] = 95; v[36] = 140; v[37] = 80; v[38] = 60;  // settling
        float med, sig;
        gl_robust(v, 72, &med, &sig);
        check("robust median ignores settling spikes (8..10)", med > 8 && med < 10, 1);
        check("robust sigma stays small (<2.5)", sig < 2.5f, 1);
        check("fallback threshold = 1.8 x quiet when walk not distinct (x10)", (long)(gl_motion_thr_fallback(10, 1) * 10 + 0.5f), 180);
    }
    // walking calibration (measured: quiet ~9 sd ~1.5, walking ~20)
    check("walk 20 vs quiet 9: threshold half way 14.5 (x10)", (long)(gl_motion_thr_from_walk(9, 1.5f, 20) * 10 + 0.5f), 145);
    check("walk 11 vs quiet 9: rejected", gl_motion_thr_from_walk(9, 1.5f, 11) < 0, 1);
    check("noisy room: half way 19.5 (x10)", (long)(gl_motion_thr_from_walk(9, 4, 30) * 10 + 0.5f), 195);
    check("today 2 s avg: 8.45+-3.43 vs 16.15 -> rejected", gl_motion_thr_from_walk(8.45f, 3.43f, 16.15f) < 0, 1);
    { float t5 = gl_motion_thr_from_walk(8.45f, 2.1f, 16.15f);
      check("5 s avg sigma ~2.1: accepted, thr 12.5..12.8", t5 > 12.5f && t5 < 12.8f, 1); }
    check("still 9+-2, moving 13 -> rejected (x1.4 rule)", gl_motion_thr_from_walk(9, 2, 12.5f) < 0, 1);
    gl_set_motion_thr(&g, 13.4f);
    int before = g.ev_count;
    for (int i = 0; i < 10; i++, t++) gl_feed(&g, t, 18, -60);
    check("after walk calibration 18 = motion", g.ev_count, before + 1);
    // sensors switched off independently
    before = g.ev_count;
    gl_use(&g, false, true);
    for (int i = 0; i < 70; i++, t++) gl_feed(&g, t, 60, -60);
    check("motion off: walking gives no event", g.ev_count, before);
    for (int i = 0; i < 4; i++, t++) gl_feed(&g, t, 60, -20);
    check("motion off, sound on: loud sound is an event", g.ev_count, before + 1);
    gl_use(&g, true, false);
    for (int i = 0; i < 70; i++, t++) gl_feed(&g, t, 10, -60);
    for (int i = 0; i < 4; i++, t++) gl_feed(&g, t, 10, -20);
    check("sound off: loud sound gives no event", g.ev_count, before + 1);
    for (int i = 0; i < 4; i++, t++) gl_feed(&g, t, 60, -60);
    check("sound off, motion on: walking is an event", g.ev_count, before + 2);
    // calibrating sound leaves the motion threshold alone
    float mthr = g.m_thr;
    gl_calibrate_sound(&g, -50);
    check("sound calibration keeps motion threshold", g.m_thr == mthr, 1);
    check("sound calibration sets sound threshold -38", (long)g.s_thr, -38);
    printf(fails ? "FAILED\n" : "ALL PASSED\n");
    return fails;
}
