// Alarms, countdown timer, stopwatch and reminders. Everything is stored in
// NVS (survives deep sleep and power loss) except the stopwatch, which lives
// in RTC memory (survives deep sleep).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#define TK_MAX_ALARMS     6
#define TK_MAX_REMINDERS  10
#define TK_TEXT_MAX       40
#define TK_SNOOZE_S       (5 * 60)
#define TK_MISSED_GRACE_S (10 * 60)  // fire events missed by up to 10 min (e.g. watch was booting)

typedef struct {
    bool used, enabled;
    uint8_t hour, minute;
    uint8_t days;            // bit0 = Monday ... bit6 = Sunday; 0 = once
    int64_t last;            // last ring that was handled (never ring it twice)
} tk_alarm_t;

typedef struct {
    bool used, done;
    int64_t when;            // epoch seconds (UTC)
    char text[TK_TEXT_MAX];
} tk_reminder_t;

typedef enum { TK_EV_NONE = 0, TK_EV_ALARM, TK_EV_SNOOZE, TK_EV_TIMER, TK_EV_REMINDER } tk_event_kind_t;

typedef struct {
    tk_event_kind_t kind;
    int index;               // alarm / reminder slot
    int64_t when;            // epoch seconds
} tk_event_t;

void tk_init(void);          // load from NVS

// alarms
tk_alarm_t *tk_alarms(void);  // TK_MAX_ALARMS entries
void tk_alarms_save(void);
int64_t tk_alarm_next(const tk_alarm_t *a, int64_t now);  // next ring time, 0 if none (pure)

// countdown timer
void tk_timer_start(uint32_t seconds);
void tk_timer_pause(void);
void tk_timer_resume(void);
void tk_timer_cancel(void);
bool tk_timer_running(void);
bool tk_timer_paused(void);
int32_t tk_timer_left(int64_t now);   // seconds, <0 when not set
uint32_t tk_timer_total(void);

// stopwatch (milliseconds, wall clock based)
void tk_sw_start(void);
void tk_sw_stop(void);
void tk_sw_reset(void);
bool tk_sw_running(void);
int64_t tk_sw_elapsed_ms(void);

// reminders
tk_reminder_t *tk_reminders(void);
void tk_reminders_save(void);

// scheduling
tk_event_t tk_next_event(int64_t now);     // earliest pending event (may be in the past = due)
void tk_event_done(tk_event_t ev, bool snooze);  // after ringing: disable once-alarm, mark reminder, ...
