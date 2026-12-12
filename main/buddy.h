#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Claude Desktop "Hardware Buddy" protocol over BLE (anthropics/claude-desktop-buddy,
// REFERENCE.md): newline-delimited JSON on the Nordic UART Service. The desktop
// sends heartbeat snapshots (sessions, a pending permission prompt) and commands;
// the watch answers permission prompts (Allow / Deny on the question screen),
// status polls and command acks. Folder push is not accepted.

void buddy_start(void);                          // once: creates the tasks
void buddy_rx(const uint8_t *data, size_t len);  // bytes written to NUS RX (NimBLE task)
void buddy_link(bool up);                        // BLE connected / disconnected
// Pairing passkey to show: code + 1000000 (so 000000 is possible), 0 = hide.
void buddy_pairing_code(uint32_t code_plus_1e6);
void buddy_ui_tick(void);  // from ui_tick (display lock held): finishes a hide that could not get the lock

bool buddy_linked(void);            // paired, encrypted, and a snapshot came in the last 30 s
bool buddy_session_running(void);  // linked and a session is generating
bool buddy_prompt_waiting(void);   // linked and the desktop waits for a permission decision
// true: leave a Desktop hook for this tool from this IPv4 address (network order) to Bluetooth; false: the hook asks
// (the linked desktop does not send this tool's prompt - Windows - or the hook comes from another computer)
bool buddy_sends_prompts(const char *tool, uint32_t ip);
void buddy_left_hook(const char *tool, uint32_t ip);  // a permission hook for this tool was left to Bluetooth
void buddy_hook_card(const char *tool, bool open);  // the hook's own question for this tool opened / closed

#define BUDDY_ENTRIES 4
typedef struct {
    bool linked;
    int total, running, waiting;
    double tokens_today;
    char msg[120];
    int n_entries;
    char entries[BUDDY_ENTRIES][120];  // newest first; "..." at the end when cut
    uint32_t approved, denied, velocity_s;
} buddy_view_t;
void buddy_view(buddy_view_t *v);  // what the "Claude Desktop" page shows
