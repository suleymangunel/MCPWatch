// cc -DTK_HOST_TEST -I../main time_test.c ../main/timekeeper.c -o /tmp/tt && /tmp/tt
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "timekeeper.h"
static int fails;
static time_t lt(int y, int mo, int d, int h, int mi) { struct tm t = {0}; t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_isdst = -1; return mktime(&t); }
static void show(const char *name, time_t got, time_t want)
{
    char g[32] = "none", w[32] = "none";
    struct tm a;
    if (got) { localtime_r(&got, &a); strftime(g, sizeof g, "%a %d.%m %H:%M", &a); }
    if (want) { localtime_r(&want, &a); strftime(w, sizeof w, "%a %d.%m %H:%M", &a); }
    int ok = got == want;
    printf("%-48s %-18s %s\n", name, g, ok ? "ok" : "<-- FAIL"); if (!ok) printf("   want %s\n", w);
    fails += !ok;
}
int main(void)
{
    setenv("TZ", "<+03>-3", 1); tzset();
    time_t now = lt(2026, 11, 18, 14, 30);   // Wednesday 14:30
    tk_init();
    tk_alarm_t a = {.used = 1, .enabled = 1, .hour = 7, .minute = 0, .days = 0};
    show("once 07:00 -> tomorrow 07:00", tk_alarm_next(&a, now), lt(2026, 11, 19, 7, 0));
    a.hour = 15;
    show("once 15:00 -> today 15:00", tk_alarm_next(&a, now), lt(2026, 11, 18, 15, 0));
    a.hour = 7; a.days = 0x1F;  // Mon-Fri
    show("weekdays 07:00 from Wed -> Thu", tk_alarm_next(&a, now), lt(2026, 11, 19, 7, 0));
    time_t fri = lt(2026, 11, 20, 8, 0);
    show("weekdays 07:00 from Fri 08:00 -> Mon", tk_alarm_next(&a, fri), lt(2026, 11, 23, 7, 0));
    a.days = 1 << 6;  // Sunday
    show("Sunday 07:00 -> Sun 22.11", tk_alarm_next(&a, now), lt(2026, 11, 22, 7, 0));
    a.enabled = 0;
    show("disabled -> none", tk_alarm_next(&a, now), 0);

    // scheduling + no double ring
    tk_alarm_t *al = tk_alarms();
    memset(al, 0, sizeof(tk_alarm_t) * TK_MAX_ALARMS);
    al[0] = (tk_alarm_t){.used = 1, .enabled = 1, .hour = 14, .minute = 25, .days = 0x7F};  // daily, 5 min ago
    tk_event_t ev = tk_next_event(now);
    show("daily 14:25, now 14:30: missed by 5 min -> due", ev.when, lt(2026, 11, 18, 14, 25));
    tk_event_done(ev, false);
    ev = tk_next_event(now);
    show("after dismiss -> tomorrow 14:25 (no double ring)", ev.when, lt(2026, 11, 19, 14, 25));
    al[1] = (tk_alarm_t){.used = 1, .enabled = 1, .hour = 14, .minute = 0, .days = 0x7F};  // 30 min ago: too old
    ev = tk_next_event(now);
    show("missed by 30 min -> not rung, next is tomorrow", ev.when, lt(2026, 11, 19, 14, 0));
    tk_reminder_t *r = tk_reminders();
    memset(r, 0, sizeof(tk_reminder_t) * TK_MAX_REMINDERS);
    r[0] = (tk_reminder_t){.used = 1, .when = lt(2026, 11, 18, 16, 0)};
    strcpy(r[0].text, "doctor");
    ev = tk_next_event(now);
    show("reminder 16:00 is next", ev.when, lt(2026, 11, 18, 16, 0));
    printf("kind reminder: %s\n", ev.kind == TK_EV_REMINDER ? "ok" : "FAIL"); fails += ev.kind != TK_EV_REMINDER;

    // a one-time alarm that was snoozed and then dismissed: switched off, not again tomorrow
    memset(al, 0, sizeof(tk_alarm_t) * TK_MAX_ALARMS);
    memset(r, 0, sizeof(tk_reminder_t) * TK_MAX_REMINDERS);
    al[0] = (tk_alarm_t){.used = 1, .enabled = 1, .hour = 14, .minute = 29, .days = 0};  // once, rang a minute ago
    ev = tk_next_event(now);
    show("once 14:29, now 14:30 -> due", ev.when, lt(2026, 11, 18, 14, 29));
    tk_event_done(ev, true);  // Snooze
    printf("once-alarm still on while snoozed: %s\n", al[0].enabled ? "ok" : "FAIL"); fails += !al[0].enabled;
    tk_event_t sn = {TK_EV_SNOOZE, 0, now + TK_SNOOZE_S};
    tk_event_done(sn, true);  // the snooze rings, Snooze again
    printf("still on after a second snooze: %s\n", al[0].enabled ? "ok" : "FAIL"); fails += !al[0].enabled;
    tk_event_done(sn, false);  // the snooze rings, Dismiss
    printf("once-alarm off after snooze + dismiss: %s\n", !al[0].enabled ? "ok" : "FAIL"); fails += al[0].enabled;
    ev = tk_next_event(now + 3600);
    show("nothing left after snooze + dismiss", ev.kind == TK_EV_NONE ? 0 : ev.when, 0);
    // a daily alarm snoozed and dismissed stays on
    al[0] = (tk_alarm_t){.used = 1, .enabled = 1, .hour = 14, .minute = 29, .days = 0x7F};
    ev = tk_next_event(now);
    tk_event_done(ev, true);
    tk_event_done(sn, false);
    printf("daily alarm stays on after snooze + dismiss: %s\n", al[0].enabled ? "ok" : "FAIL"); fails += !al[0].enabled;
    printf(fails ? "FAILED\n" : "ALL PASSED\n");
    return fails;
}
