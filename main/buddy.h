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

bool buddy_session_running(void);  // the last snapshot said a session is generating
bool buddy_prompt_waiting(void);   // the desktop waits for a permission decision
