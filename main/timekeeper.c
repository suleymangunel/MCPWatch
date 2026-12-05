#include "timekeeper.h"

#include <string.h>
#include <sys/time.h>

#ifndef TK_HOST_TEST
#include "esp_attr.h"
#include "esp_log.h"
#include "nvs.h"
static const char *TAG = "time";
#define RTC_KEEP RTC_DATA_ATTR
#else
#define RTC_KEEP
#define ESP_LOGI(...)
#endif

static tk_alarm_t s_alarms[TK_MAX_ALARMS];
static tk_reminder_t s_rem[TK_MAX_REMINDERS];

// countdown (NVS): end time while running, remaining seconds while paused
static int64_t s_timer_end;
static int32_t s_timer_paused_left = -1;
static uint32_t s_timer_total;
static int64_t s_snooze_until;
static int s_snooze_alarm = -1;

// stopwatch (RTC memory: survives deep sleep, reset on power loss)
RTC_KEEP static int64_t s_sw_start_ms;
RTC_KEEP static int64_t s_sw_acc_ms;
RTC_KEEP static bool s_sw_run;

/* ---------- persistence ---------- */

#ifndef TK_HOST_TEST
#include "settings.h"
static const char *NS = SETTINGS_NVS_NS;

static void save_blob(const char *key, const void *d, size_t n)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, key, d, n);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void load_blob(const char *key, void *d, size_t n)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        size_t len = n;
        if (nvs_get_blob(h, key, d, &len) != ESP_OK || len != n) memset(d, 0, n);
        nvs_close(h);
    }
}
#else
static void save_blob(const char *k, const void *d, size_t n) { (void)k; (void)d; (void)n; }
static void load_blob(const char *k, void *d, size_t n) { (void)k; memset(d, 0, n); }
#endif

typedef struct {
    int64_t timer_end;
    int32_t timer_paused_left;
    uint32_t timer_total;
    int64_t snooze_until;
    int32_t snooze_alarm;
} tk_state_t;

static void state_save(void)
{
    tk_state_t st = {s_timer_end, s_timer_paused_left, s_timer_total, s_snooze_until, s_snooze_alarm};
    save_blob("tk_state", &st, sizeof(st));
}

void tk_init(void)
{
    load_blob("tk_alarms", s_alarms, sizeof(s_alarms));
    load_blob("tk_rem", s_rem, sizeof(s_rem));
    tk_state_t st;
    load_blob("tk_state", &st, sizeof(st));
    if (st.timer_total || st.timer_end || st.snooze_until) {
        s_timer_end = st.timer_end;
        s_timer_paused_left = st.timer_paused_left;
        s_timer_total = st.timer_total;
        s_snooze_until = st.snooze_until;
        s_snooze_alarm = st.snooze_alarm;
    } else {
        s_timer_paused_left = -1;
    }
}

tk_alarm_t *tk_alarms(void) { return s_alarms; }
void tk_alarms_save(void) { save_blob("tk_alarms", s_alarms, sizeof(s_alarms)); }
tk_reminder_t *tk_reminders(void) { return s_rem; }
void tk_reminders_save(void) { save_blob("tk_rem", s_rem, sizeof(s_rem)); }

/* ---------- alarm math (local time) ---------- */

int64_t tk_alarm_next(const tk_alarm_t *a, int64_t now)
{
    if (!a->used || !a->enabled) return 0;
    time_t t = (time_t)now;
    struct tm base;
    localtime_r(&t, &base);
    for (int d = 0; d <= 7; d++) {
        struct tm c = base;
        c.tm_mday += d;
        c.tm_hour = a->hour;
        c.tm_min = a->minute;
        c.tm_sec = 0;
        c.tm_isdst = -1;
        time_t cand = mktime(&c);  // normalises the date
        if (cand <= now) continue;
        if (a->days == 0) return cand;                 // once: first future occurrence
        int wd = (c.tm_wday + 6) % 7;                  // Monday = 0
        if (a->days & (1 << wd)) return cand;
    }
    return 0;
}

/* ---------- countdown ---------- */

static int64_t now_s(void) { return (int64_t)time(NULL); }

void tk_timer_start(uint32_t seconds)
{
    s_timer_total = seconds;
    s_timer_end = now_s() + seconds;
    s_timer_paused_left = -1;
    state_save();
}

void tk_timer_pause(void)
{
    if (!s_timer_end) return;
    s_timer_paused_left = (int32_t)(s_timer_end - now_s());
    if (s_timer_paused_left < 0) s_timer_paused_left = 0;
    s_timer_end = 0;
    state_save();
}

void tk_timer_resume(void)
{
    if (s_timer_paused_left < 0) return;
    s_timer_end = now_s() + s_timer_paused_left;
    s_timer_paused_left = -1;
    state_save();
}

void tk_timer_cancel(void)
{
    s_timer_end = 0;
    s_timer_paused_left = -1;
    s_timer_total = 0;
    state_save();
}

bool tk_timer_running(void) { return s_timer_end != 0; }
bool tk_timer_paused(void) { return s_timer_paused_left >= 0; }
uint32_t tk_timer_total(void) { return s_timer_total; }

int32_t tk_timer_left(int64_t now)
{
    if (s_timer_end) {
        int64_t l = s_timer_end - now;
        return (int32_t)(l < 0 ? 0 : l);
    }
    return s_timer_paused_left;
}

/* ---------- stopwatch ---------- */

static int64_t now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

void tk_sw_start(void)
{
    if (s_sw_run) return;
    s_sw_start_ms = now_ms();
    s_sw_run = true;
}

void tk_sw_stop(void)
{
    if (!s_sw_run) return;
    s_sw_acc_ms += now_ms() - s_sw_start_ms;
    s_sw_run = false;
}

void tk_sw_reset(void)
{
    s_sw_run = false;
    s_sw_acc_ms = 0;
}

bool tk_sw_running(void) { return s_sw_run; }
int64_t tk_sw_elapsed_ms(void) { return s_sw_acc_ms + (s_sw_run ? now_ms() - s_sw_start_ms : 0); }

/* ---------- scheduling ---------- */

static void consider(tk_event_t *best, tk_event_kind_t k, int idx, int64_t when)
{
    if (!when) return;
    if (best->kind == TK_EV_NONE || when < best->when) {
        best->kind = k;
        best->index = idx;
        best->when = when;
    }
}

tk_event_t tk_next_event(int64_t now)
{
    tk_event_t best = {TK_EV_NONE, -1, 0};
    // alarms: also look a little back so a ring missed while booting still fires
    for (int i = 0; i < TK_MAX_ALARMS; i++) {
        int64_t from = now - TK_MISSED_GRACE_S;
        if (s_alarms[i].last > from) from = s_alarms[i].last;
        consider(&best, TK_EV_ALARM, i, tk_alarm_next(&s_alarms[i], from));
    }
    if (s_snooze_until) consider(&best, TK_EV_SNOOZE, s_snooze_alarm, s_snooze_until);
    if (s_timer_end) consider(&best, TK_EV_TIMER, -1, s_timer_end);
    for (int i = 0; i < TK_MAX_REMINDERS; i++) {
        tk_reminder_t *r = &s_rem[i];
        if (r->used && !r->done && r->when >= now - TK_MISSED_GRACE_S) consider(&best, TK_EV_REMINDER, i, r->when);
    }
    return best;
}

void tk_event_done(tk_event_t ev, bool snooze)
{
    switch (ev.kind) {
    case TK_EV_ALARM:
    case TK_EV_SNOOZE:
        s_snooze_until = 0;
        if (snooze) {
            s_snooze_until = now_s() + TK_SNOOZE_S;
            s_snooze_alarm = ev.index;
        }
        if (ev.kind == TK_EV_ALARM && ev.index >= 0) {
            s_alarms[ev.index].last = ev.when;           // this occurrence is handled
            if (s_alarms[ev.index].days == 0 && !snooze) s_alarms[ev.index].enabled = false;  // once-alarm
            tk_alarms_save();
        } else if (ev.kind == TK_EV_SNOOZE && !snooze && ev.index >= 0 && ev.index < TK_MAX_ALARMS &&
                   s_alarms[ev.index].days == 0 && s_alarms[ev.index].enabled) {
            // the snoozed ring of a one-time alarm was dismissed: that alarm is done too (it used to stay
            // on and ring again the next day at the same time)
            s_alarms[ev.index].enabled = false;
            tk_alarms_save();
        }
        // a repeating alarm moves on by itself (next occurrence is in the future)
        state_save();
        break;
    case TK_EV_TIMER:
        tk_timer_cancel();
        break;
    case TK_EV_REMINDER:
        if (ev.index >= 0) {
            s_rem[ev.index].done = true;
            tk_reminders_save();
        }
        break;
    default:
        break;
    }
    ESP_LOGI(TAG, "event %d done (snooze %d)", ev.kind, snooze);
}
