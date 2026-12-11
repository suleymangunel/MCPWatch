#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
// Questions from Claude (MCP) on the watch screen. Called from the web server
// task; they block until the user answers or the timeout passes. One at a time.
typedef enum { UI_ASK_OK = 0, UI_ASK_TIMEOUT, UI_ASK_CANCELLED, UI_ASK_BUSY, UI_ASK_ERROR } ui_ask_result_t;

#define UI_ASK_MAX_BUTTONS 4
// A message longer than this is shown as its first and last UI_ASK_MSG_PART bytes with "\n...\n" between
// (2026-12-10, the user's rule, first 2 KB, then 1 KB after a try on the watch: every path - MCP, hooks, the queue, Bluetooth, Codex; the buttons stay the same).
// The result is never longer than UI_ASK_MSG_MAX, so fitting an already fitted text changes nothing.
#define UI_ASK_MSG_MAX  1024
#define UI_ASK_MSG_PART ((UI_ASK_MSG_MAX - 5) / 2)
// Shows the message and 1..4 buttons; *index = the button pressed.
ui_ask_result_t ui_ask_choice(bool codex, const char *message, const char *const *buttons, int n, int timeout_s, int *index);
// Shows the message and a keyboard (Turkish letters); the typed text goes to out.
ui_ask_result_t ui_ask_text(bool codex, const char *message, const char *placeholder, int timeout_s, char *out, size_t out_len);
bool ui_ask_notice_open(void);  // a notification card is on the screen (until OK or its time)
bool ui_ask_active(void);   // a question is on the screen: keep the watch awake
// Notification: the message with an OK button for `seconds`; chime + vibration unless
// quiet. Returns at once (nothing is waited for). A newer one replaces the older.
bool ui_ask_notify(bool codex, const char *message, int seconds, bool quiet);
// The same card with the watch's own heading (no Claude logo), e.g. a battery warning.
bool ui_ask_alert(const char *title, uint32_t color, const char *message, int seconds);
// Closes the open question from outside (it returns UI_ASK_CANCELLED), e.g. when a
// Claude Desktop permission prompt was answered on the computer.
void ui_ask_dismiss(void);
