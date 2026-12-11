#pragma once
#include <stdbool.h>
#include <stdint.h>
// Question queue on the Mac (common/watch_queue.py, port 8765). When enabled the
// watch looks at the queue after every wake-up and every 15 s while awake,
// shows waiting questions and posts the answers.
void queue_init(void);              // starts the checking task
// called by the watch face while it types its lines after a wake-up
void queue_gate_wifi(void);         // "WIFI" line written: Wi-Fi starts (if Settings or this option wants it)
void queue_gate_mcp(void);          // "MCP SRV" line written: look at the queue
void queue_set_enabled(bool on);
bool queue_enabled(void);
bool queue_busy(void);
bool queue_checking(void);          // looking at the queue now (MCP sign blinks)
bool queue_replied(void);           // answer delivered, round finishing              // first check after wake-up still running: do not sleep yet
// A macOS notification through the queue server (POST /notice). Blocks a few seconds.
bool queue_post_notice(const char *title, const char *text);
// The same, left to the queue task: sent now or when Wi-Fi is back (within 30 minutes).
void queue_notice_later(const char *title, const char *text);
const char *queue_host(void);       // Mac's mDNS name (e.g. my-mac.local), "" = broadcast only
const char *queue_status(void);     // last result, for the screen
// while awake with Wi-Fi on: look at the queue again every N minutes
void queue_set_interval(int minutes);
void queue_check_now(void);
// Sleep between checks (MCP menu, only with an interval of queue_sleep_min() or more):
// the watch wakes from deep sleep by timer, checks silently and sleeps again.
#define QUEUE_SLEEP_MIN     15  // normal minimum (battery)
#define QUEUE_SLEEP_MIN_DEV 1   // Settings > Developer mode: for tests
int queue_sleep_min(void);
void queue_dev_mode_off(void);           // Developer mode switched off: drop a too-short timer
bool queue_sleep_allowed(void);          // interval >= queue_sleep_min()
bool queue_sleep_enabled(void);          // allowed and switched on
void queue_set_sleep(bool on);
void queue_timer_restart(void);          // "Set timer": count the interval from now
int64_t queue_next_check_in(int64_t now);  // seconds to the next check, -1 = no timed wake
void queue_set_silent(bool on);          // timed wake: no Morse / blink delay
// woke by an alarm timer while "Sleep between checks" is on: no automatic checks this
// time ("Check messages now" still works); the timed check comes at its own time
void queue_suppress_auto(bool on);
bool queue_incoming(void);               // a question was just fetched (shown in a moment)         // MCP menu "Check messages now": look at the queue at once
int queue_interval(void);
