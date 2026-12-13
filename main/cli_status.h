#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_http_server.h"

// Claude Code in the terminal, seen through its hooks: mac/watch_event.sh (Windows: the hook
// runs watch_queue.py hook-event) posts each hook's JSON (PreToolUse, UserPromptSubmit,
// Notification, Stop, SessionStart/End) to POST /hook/event, signed (2026-12-11). The watch keeps what Claude is doing, like the
// Hardware Buddy link does for Claude Desktop.

esp_err_t cli_event_handle(httpd_req_t *req);

bool cli_working(void);  // a prompt or a tool in the last 2 minutes, not stopped since
bool cli_waiting(void);  // Claude Code waits for the user (Notification), in the last 10 minutes

#define CLI_ENTRIES 4
typedef struct {
    bool seen;         // any event since the watch started
    bool working, waiting;
    uint32_t age_s;    // seconds since the last event
    uint32_t events;
    char now[120];
    int n_entries;
    char entries[CLI_ENTRIES][120];  // newest first
} cli_view_t;
void cli_view(cli_view_t *v);  // what the "Claude Code" page shows
