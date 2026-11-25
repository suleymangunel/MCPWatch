#pragma once

#include <stdbool.h>

#define BLE_DEVICE_NAME "AMOLED-Saat"

// Bluetooth LE: when on, the watch advertises as BLE_DEVICE_NAME (no
// services yet). The stack is only loaded while it is on.
void ble_set_enabled(bool on);
bool ble_is_enabled(void);
