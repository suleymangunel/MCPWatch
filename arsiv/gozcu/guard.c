#include "guard.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "alert.h"
#include "csi_motion.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "file_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mcp_server.h"
#include "mic.h"
#include "settings.h"
#include "wifi_mgr.h"

static const char *TAG = "guard";

#define WINDOW_MS   500
#define SMOOTH_N    10     // x 0.5 s = 5 s average (2 s left still/moving overlapping)

static gl_state_t *s_g;            // PSRAM
static SemaphoreHandle_t s_lock;
static bool s_enabled, s_running, s_use_m, s_use_s, s_have_m, s_have_s;
static TaskHandle_t s_task;
static volatile float s_last_jitter;
static volatile uint32_t s_last_frames;

void guard_debug(float *jitter, uint32_t *frames) { *jitter = s_last_jitter; *frames = s_last_frames; }

/* ---------- calibration ----------
 * Motion: beep, 5 s, 20 s still / beep, 5 s, 20 s moving / beep, 5 s, 20 s still / 3 beeps.
 * Sound:  beep, 5 s, 20 s silent / 3 beeps.
 * Steps count from 1, odd steps are the 5 s pauses. */
#define LEAD_S  5
#define PHASE_S 20
#define STEP_WINDOWS(step) (((step) & 1 ? LEAD_S : PHASE_S) * 1000 / WINDOW_MS)

static volatile int s_cal_kind;    // guard_cal_t
static volatile int s_cal_step;    // 0 none, -1 requested, 1..
static volatile int s_cal_left;    // windows left in the step
#define SETTLE_W 10        // first 5 s of each measuring step are not used (5 s average lag, settling)
static float s_qm[2 * PHASE_S * 1000 / WINDOW_MS], s_qs[2 * PHASE_S * 1000 / WINDOW_MS];
static float s_wm[PHASE_S * 1000 / WINDOW_MS];
static int s_q_n, s_w_n;
static int s_skip;                 // windows ignored after the final beeps (loud)
static char s_cal_msg[110];

static void load_cal(void)
{
    int32_t mm = settings_get_i32("g_mm", -1);
    if (mm >= 0) {
        gl_calibrate_motion(s_g, mm / 100.0f, settings_get_i32("g_ms", 0) / 100.0f);
        int32_t mt = settings_get_i32("g_mt", -1);  // from the moving step
        if (mt > 0) gl_set_motion_thr(s_g, mt / 100.0f);
    }
    int32_t sm = settings_get_i32("g_sm2", 1);    // own key: old combined values are not reused
    if (sm <= 0) gl_calibrate_sound(s_g, sm / 100.0f);
}

void guard_init(void)
{
    s_g = heap_caps_calloc(1, sizeof(gl_state_t), MALLOC_CAP_SPIRAM);
    s_lock = xSemaphoreCreateMutex();
    gl_init(s_g);
    load_cal();
    s_enabled = settings_get_flag("guard_on");
    s_use_m = settings_get_i32("g_use_m", 1) != 0;
    s_use_s = settings_get_i32("g_use_s", 1) != 0;
    gl_use(s_g, s_use_m, s_use_s);
}

static void cal_enter(int step)
{
    s_cal_step = step;
    s_cal_left = STEP_WINDOWS(step);
    if (step & 1) alert_beeps(1);
}

static void cal_finish_motion(void)
{
    float q, sd, w, wsd;
    gl_robust(s_qm, s_q_n, &q, &sd);
    gl_robust(s_wm, s_w_n, &w, &wsd);
    float thr = gl_motion_thr_from_walk(q, sd, w);
    bool distinct = thr > 0;
    if (!distinct) thr = gl_motion_thr_fallback(q, sd);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    gl_calibrate_motion(s_g, q, sd);
    gl_set_motion_thr(s_g, thr);
    xSemaphoreGive(s_lock);
    settings_set_i32("g_mm", (int32_t)lroundf(q * 100));
    settings_set_i32("g_ms", (int32_t)lroundf(sd * 100));
    settings_set_i32("g_mt", (int32_t)lroundf(thr * 100));
    if (distinct) snprintf(s_cal_msg, sizeof(s_cal_msg), "Motion: still %.1f, moving %.1f\nThreshold %.1f", q, w, thr);
    else snprintf(s_cal_msg, sizeof(s_cal_msg), "Motion: moving %.1f close to still %.1f\nThreshold %.1f. Try moving between router and watch", w, q, thr);
    ESP_LOGI(TAG, "motion calibrated: still median %.2f sigma %.2f (n %d), moving median %.2f (n %d) -> thr %.2f%s", q,
             sd, s_q_n, w, s_w_n, thr, distinct ? "" : " (moving not distinct, fallback)");
}

static void cal_finish_sound(void)
{
    float sm, ssd;
    gl_robust(s_qs, s_q_n, &sm, &ssd);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    gl_calibrate_sound(s_g, sm);
    float thr = s_g->s_thr;
    xSemaphoreGive(s_lock);
    settings_set_i32("g_sm2", (int32_t)lroundf(sm * 100));
    snprintf(s_cal_msg, sizeof(s_cal_msg), "Sound: silent room %.0f dB\nThreshold %.0f dB", sm, thr);
    ESP_LOGI(TAG, "sound calibrated: median %.1f dB sigma %.1f -> thr %.1f dB", sm, ssd, thr);
}

static void cal_step(float m, float sdb)
{
    int step = s_cal_step;
    bool motion = s_cal_kind == GUARD_CAL_MOTION;
    bool settled = STEP_WINDOWS(step) - s_cal_left >= SETTLE_W;
    if ((step == 2 || step == 6) && settled && s_q_n < (int)(sizeof(s_qm) / sizeof(s_qm[0]))) {  // still / silent
        s_qm[s_q_n] = m;
        s_qs[s_q_n] = sdb;
        s_q_n++;
    } else if (step == 4 && settled && s_w_n < (int)(sizeof(s_wm) / sizeof(s_wm[0]))) {  // moving
        s_wm[s_w_n++] = m;
    }
    if (--s_cal_left > 0) return;
    int last = motion ? 6 : 2;
    if (step < last) {
        cal_enter(step + 1);
        return;
    }
    s_cal_step = 0;
    if (s_q_n > 4) {
        if (motion) cal_finish_motion();
        else cal_finish_sound();
    }
    alert_beeps(3);
    s_skip = 4;
}

/* ---------- measuring ---------- */

static void guard_task(void *arg)
{
    (void)arg;
    TickType_t last = xTaskGetTickCount();
    static float hist[SMOOTH_N];
    int hi = 0, hn = 0;
    while (s_running) {
        // sound: loudest 100 ms sample in the window
        float sdb = -120;
        for (int i = 0; i < WINDOW_MS / 100; i++) {
            vTaskDelayUntil(&last, pdMS_TO_TICKS(100));
            if (s_have_s) {
                float d = mic_db();
                if (d > sdb) sdb = d;
            }
        }
        float m = 0;
        if (s_have_m) {
            uint32_t frames;
            float jit;
            float raw = csi_motion_take(&frames, &jit);
            s_last_jitter = jit;
            s_last_frames = frames;
            if (frames < 3) continue;  // no CSI frames: router not answering
            // 5 s moving average: walking keeps the pattern disturbed, single-window noise averages out
            hist[hi] = raw;
            hi = (hi + 1) % SMOOTH_N;
            if (hn < SMOOTH_N) hn++;
            for (int k = 0; k < hn; k++) m += hist[k];
            m /= hn;
        }
        int64_t now = time(NULL);
        // live values for the meters, also while calibrating / settling (gl_feed is not called then)
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_g->m_now = m;
        s_g->s_now = sdb;
        xSemaphoreGive(s_lock);

        if (s_cal_step < 0) {  // just requested: beep from this task, not the UI
            cal_enter(1);
            continue;
        }
        if (s_cal_step > 0) {
            cal_step(m, sdb);
            continue;
        }
        if (s_skip > 0) {
            s_skip--;
            continue;
        }
        xSemaphoreTake(s_lock, portMAX_DELAY);
        int started = gl_feed(s_g, now, m, sdb);
        xSemaphoreGive(s_lock);
        if (started) {
            ESP_LOGI(TAG, "%s%s (motion %.1f, sound %.1f dB)", started & 1 ? "MOTION " : "",
                     started & 2 ? "SOUND" : "", m, sdb);
        }
    }
    s_task = NULL;
    vTaskDelete(NULL);
}

static bool s_srv_held;  // our reference on the web server (MCP)

static void start(void)
{
    if (s_running || (!s_use_m && !s_use_s)) return;
    s_have_m = s_use_m && csi_motion_start();
    s_have_s = s_use_s && mic_acquire();
    if ((s_use_m && !s_have_m) || (s_use_s && !s_have_s)) {  // a sensor that should run did not start
        if (s_have_m) csi_motion_stop();
        if (s_have_s) mic_release();
        s_have_m = s_have_s = false;
        return;
    }
    if (!s_srv_held) s_srv_held = file_server_start();  // MCP lives on the web server
    s_skip = 20;  // first 10 s: CSI (fresh Wi-Fi link) and the mic are still settling
    s_running = true;
    xTaskCreatePinnedToCore(guard_task, "guard", 4096, NULL, 4, &s_task, 1);
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    ESP_LOGI(TAG, "watching (%s%s) - MCP at http://%s/mcp token %s (USB log only)", s_use_m ? "motion " : "",
             s_use_s ? "sound" : "", st.ip, mcp_token());
}

// keep_server: sensor change only, MCP stays reachable
static void stop_ex(bool keep_server)
{
    if (s_running) {
        s_running = false;
        s_cal_step = 0;
        for (int i = 0; i < 100 && s_task; i++) vTaskDelay(pdMS_TO_TICKS(10));
        if (s_have_m) csi_motion_stop();
        if (s_have_s) mic_release();
        s_have_m = s_have_s = false;
        ESP_LOGI(TAG, "stopped%s", keep_server ? " (sensors change)" : "");
    }
    if (!keep_server && s_srv_held) {
        file_server_stop();
        s_srv_held = false;
    }
}

static void stop(void) { stop_ex(false); }

// Start / stop only ever happen in guard_tick() (main loop). The UI and MCP
// requests just record what they want: an MCP call runs inside the web server,
// and stopping the server from its own handler would hang it.
static volatile bool s_restart;

void guard_set_enabled(bool on)
{
    s_enabled = on;
    settings_set_flag("guard_on", on);
}

void guard_set_sensors(bool motion, bool sound)
{
    if (motion == s_use_m && sound == s_use_s) return;
    s_use_m = motion;
    s_use_s = sound;
    settings_set_i32("g_use_m", motion);
    settings_set_i32("g_use_s", sound);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    gl_use(s_g, motion, sound);
    xSemaphoreGive(s_lock);
    s_restart = true;  // sensors change: restart on the next tick
}

void guard_sensors(bool *motion, bool *sound)
{
    *motion = s_use_m;
    *sound = s_use_s;
}

bool guard_enabled(void) { return s_enabled; }
bool guard_running(void) { return s_running; }

void guard_tick(void)
{
    if (s_restart) {
        s_restart = false;
        stop_ex(true);
    }
    if (!s_enabled) {
        stop();
        return;
    }
    wifi_mgr_status_t st;
    wifi_mgr_get_status(&st);
    bool ok = st.state == WIFI_MGR_CONNECTED;
    if (ok && !s_running) start();
    else if (!ok && s_running) stop();
}

bool guard_calibrate_start(guard_cal_t kind)
{
    if (!s_running || s_cal_step) return false;
    if ((kind == GUARD_CAL_MOTION && !s_have_m) || (kind == GUARD_CAL_SOUND && !s_have_s)) return false;
    s_cal_msg[0] = 0;
    s_q_n = s_w_n = 0;
    s_cal_kind = kind;
    s_cal_step = -1;  // the guard task enters step 1 (and beeps) on its next window
    return true;
}

void guard_calibrate_cancel(void) { s_cal_step = 0; }
guard_cal_t guard_calibrating(void) { return s_cal_step ? (guard_cal_t)s_cal_kind : GUARD_CAL_NONE; }
int guard_calibrate_step(void) { return s_cal_step < 0 ? 1 : s_cal_step; }
int guard_calibrate_left(void) { return s_cal_step > 0 ? (s_cal_left * WINDOW_MS + 999) / 1000 : 0; }
const char *guard_calibrate_msg(void) { return s_cal_msg; }
bool guard_motion_calibrated(void) { return settings_get_i32("g_mm", -1) >= 0; }
bool guard_sound_calibrated(void) { return settings_get_i32("g_sm2", 1) <= 0; }

void guard_live(float *m, float *mt, float *s, float *st, bool *cal)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *m = s_g->m_now;
    *mt = s_g->m_thr;
    *s = s_g->s_now;
    *st = s_g->s_thr;
    *cal = s_g->m_cal;
    xSemaphoreGive(s_lock);
}

gl_summary_t guard_summary(int minutes)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    gl_summary_t r = gl_summary(s_g, time(NULL), minutes);
    xSemaphoreGive(s_lock);
    return r;
}

int guard_events(gl_event_t *out, int max)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int n = gl_events(s_g, out, max);
    xSemaphoreGive(s_lock);
    return n;
}
