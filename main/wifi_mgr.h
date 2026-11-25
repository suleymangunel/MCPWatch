#pragma once

#include <stdbool.h>
#include <stdint.h>

#define WIFI_MGR_MAX_APS 16

typedef enum {
    WIFI_MGR_OFF = 0,
    WIFI_MGR_IDLE,         // on, no saved network
    WIFI_MGR_CONNECTING,
    WIFI_MGR_CONNECTED,
    WIFI_MGR_FAILED,       // wrong password / not found
} wifi_mgr_state_t;

typedef struct {
    char ssid[33];
    int8_t rssi;
    bool secure;
} wifi_mgr_ap_t;

typedef struct {
    wifi_mgr_state_t state;
    char ssid[33];
    char ip[16];
    int8_t rssi;
    bool time_synced;      // NTP done since boot
} wifi_mgr_status_t;

// Wi-Fi is started lazily: nothing is allocated until wifi_mgr_set_enabled(true).
void wifi_mgr_set_enabled(bool on);
bool wifi_mgr_is_enabled(void);
void wifi_mgr_get_status(wifi_mgr_status_t *st);
// Scan runs in the background; poll wifi_mgr_scan_results() until it returns >= 0.
void wifi_mgr_scan_start(void);
int wifi_mgr_scan_results(wifi_mgr_ap_t *out, int max);  // -1 while scanning
// Saves the credentials (flash) and connects.
void wifi_mgr_connect(const char *ssid, const char *password);
const char *wifi_mgr_state_str(wifi_mgr_state_t s);
// true: no modem power save (reachable at all times, more current) - used
// while the file server runs; measured: with power save at -71 dBm the
// watch missed beacons every ~9 s and did not answer at all.
void wifi_mgr_set_performance(bool on);
