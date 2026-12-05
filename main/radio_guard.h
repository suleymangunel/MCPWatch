#pragma once
// A short lock around "the radio is being switched on" (Wi-Fi start, Bluetooth controller start) and
// around making the MCP token: with the radio off the token needs bootloader_random_enable(), which
// must not run while the radio starts (claude-collab 13, item 4).
void radio_guard_take(void);
void radio_guard_give(void);
