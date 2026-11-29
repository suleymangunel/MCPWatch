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
    uint8_t auth;   // wifi_auth_mode_t (Open, WPA2, WPA3, ...), see wifi_mgr_auth_str()
    bool known;     // a saved network
} wifi_mgr_ap_t;

// Saved networks: every network the watch connected to is kept (NVS, one blob,
// most recent first, at most WIFI_MGR_MAX_KNOWN). When the current one cannot be
// reached, the watch scans and joins the strongest saved network with auto-join on.
#define WIFI_MGR_MAX_KNOWN 10
typedef struct {
    char ssid[33];
    uint8_t auth;
    bool autojoin;
} wifi_mgr_known_t;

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
int wifi_mgr_known_list(wifi_mgr_known_t *out, int max);  // most recent first
bool wifi_mgr_is_known(const char *ssid);
bool wifi_mgr_connect_known(const char *ssid);  // with the saved password; false if not saved
void wifi_mgr_forget(const char *ssid);         // also disconnects when it is the current network
void wifi_mgr_set_autojoin(const char *ssid, bool on);
const char *wifi_mgr_auth_str(uint8_t auth);    // "Open", "WPA2", "WPA2/WPA3", ...
const char *wifi_mgr_state_str(wifi_mgr_state_t s);
// true: no modem power save (reachable at all times, more current) - used
// while the file server runs; measured: with power save at -71 dBm the
// watch missed beacons every ~9 s and did not answer at all.
void wifi_mgr_set_performance(bool on);
