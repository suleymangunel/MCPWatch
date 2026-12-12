#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Bluetooth LE name prefix. Claude Desktop's Hardware Buddy picker lists devices
// whose name starts with "Claude"; the last MAC bytes are appended
// (e.g. "Claude-MCPWatch-3C3C"). Only the Bluetooth name: the project, the
// screens and the network name stay "MCPWatch".
#define BLE_NAME_PREFIX "Claude-MCPWatch"

// Bluetooth LE: when on, the watch advertises the Nordic UART Service and
// speaks the Claude Desktop Hardware Buddy protocol (buddy.c). Pairing uses LE
// Secure Connections with a passkey shown on the watch; bonds are kept in NVS.
// The stack is only loaded while it is on.
void ble_set_enabled(bool on);
bool ble_is_enabled(void);

const char *ble_name(void);    // the advertised name (valid once the stack runs)
bool ble_connected(void);
bool ble_encrypted(void);      // the link is encrypted (paired / bonded)
bool ble_peer_id(uint8_t out[6]);  // the linked computer's identity address
// Sends one JSON line (a '\n' is added) as notifications on the NUS TX
// characteristic, split at the MTU. False when not connected / not encrypted.
bool ble_send_line(const char *json);
void ble_forget_bonds(void);   // erase every stored bond (Hardware Buddy "Forget")
// Ask the desktop for a fast connection interval (folder push) or back to the normal one.
void ble_set_fast(bool fast);
