#include "wifi_mgr.h"

#include <string.h>

#include "clock.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "radio_guard.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "nvs.h"
#include "settings.h"

static const char *TAG = "wifi";

static bool s_inited, s_started, s_enabled;
static bool s_perf;
static wifi_mgr_state_t s_state = WIFI_MGR_OFF;
static char s_ssid[33];
static char s_ip[16];
static bool s_time_synced;
static int s_retries;
static SemaphoreHandle_t s_lock;

static EXT_RAM_BSS_ATTR wifi_mgr_ap_t s_aps[WIFI_MGR_MAX_APS];
static int s_ap_count = -1;  // -1 = scanning / no result yet

static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

/* ---------- saved networks ---------- */
// One NVS blob ("wifi_known"), most recent first. 104 bytes per network. The
// password stays as plain as esp_wifi's own storage keeps it.
typedef struct {
    char ssid[33];
    char pass[65];
    uint8_t auth;
    uint8_t autojoin;
    uint8_t pad[4];
} known_t;
static EXT_RAM_BSS_ATTR known_t s_known[WIFI_MGR_MAX_KNOWN];
static int s_known_n;
static esp_timer_handle_t s_save_timer;
static bool s_auto_round;  // an auto-join scan was made in this failure round
static bool s_auto_scan;   // the running scan looks for a saved network

static int known_find(const char *ssid)  // lock held
{
    for (int i = 0; i < s_known_n; i++)
        if (!strcmp(s_known[i].ssid, ssid)) return i;
    return -1;
}

// NVS writes from the esp_timer task (internal stack), not from the Wi-Fi event task
static void save_cb(void *arg)
{
    (void)arg;
    size_t len = sizeof(known_t) * WIFI_MGR_MAX_KNOWN;
    known_t *copy = heap_caps_malloc(len, MALLOC_CAP_INTERNAL);  // flash is written from internal RAM
    if (!copy) return;
    lock();
    int n = s_known_n;
    memcpy(copy, s_known, sizeof(known_t) * n);
    unlock();
    nvs_handle_t h;
    if (nvs_open(SETTINGS_NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        if (n) nvs_set_blob(h, "wifi_known", copy, sizeof(known_t) * n);
        else nvs_erase_key(h, "wifi_known");
        nvs_commit(h);
        nvs_close(h);
    }
    free(copy);
    ESP_LOGI(TAG, "saved networks: %d (%u bytes)", n, (unsigned)(sizeof(known_t) * n));
}

static void save_later(void)
{
    if (!s_save_timer) {
        const esp_timer_create_args_t a = {.callback = save_cb, .name = "wifi_save"};
        if (esp_timer_create(&a, &s_save_timer) != ESP_OK) return;
    }
    esp_timer_stop(s_save_timer);
    esp_timer_start_once(s_save_timer, 200000);
}

static void known_load(void)
{
    nvs_handle_t h;
    size_t len = sizeof(s_known);
    s_known_n = 0;
    if (nvs_open(SETTINGS_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, "wifi_known", s_known, &len) == ESP_OK) s_known_n = len / sizeof(known_t);
        nvs_close(h);
    }
}

// a successful connection: to the front of the list (added when new)
static void known_touch(const char *ssid, const char *pass, uint8_t auth)  // lock held
{
    int i = known_find(ssid);
    known_t k = {0};
    if (i >= 0) {
        k = s_known[i];
        memmove(&s_known[1], &s_known[0], sizeof(known_t) * i);
    } else {
        k.autojoin = 1;
        int n = s_known_n < WIFI_MGR_MAX_KNOWN ? s_known_n : WIFI_MGR_MAX_KNOWN - 1;  // the oldest drops out
        memmove(&s_known[1], &s_known[0], sizeof(known_t) * n);
        s_known_n = n + 1;
    }
    strlcpy(k.ssid, ssid, sizeof(k.ssid));
    strlcpy(k.pass, pass, sizeof(k.pass));
    k.auth = auth;
    s_known[0] = k;
}

// the current network cannot be reached: scan once for a saved one (auto-join on)
static bool auto_scan_start(void)  // lock held
{
    if (s_auto_round) return false;
    int cand = 0;
    for (int i = 0; i < s_known_n; i++)
        if (s_known[i].autojoin) cand++;
    if (!cand || (cand == 1 && known_find(s_ssid) >= 0 && s_known[known_find(s_ssid)].autojoin)) return false;
    s_auto_round = true;
    s_auto_scan = true;
    wifi_scan_config_t sc = {.show_hidden = false};
    if (esp_wifi_scan_start(&sc, false) != ESP_OK) {
        s_auto_scan = false;
        return false;
    }
    ESP_LOGI(TAG, "looking for a saved network");
    return true;
}

// After the quick retries fail (FAILED), try again later instead of staying off the
// network until the user steps in: 30 s, 1, 2, 4 min, then every 5 min. A lost AP,
// a router restart or a long Bluetooth-coexistence gap then heals by itself.
#define RETRY_FIRST_US (30 * 1000000LL)
#define RETRY_MAX_US (300 * 1000000LL)
static esp_timer_handle_t s_retry_timer;
static int64_t s_retry_us = RETRY_FIRST_US;

static void retry_cb(void *arg)
{
    (void)arg;
    lock();
    bool go = s_enabled && s_started && s_state == WIFI_MGR_FAILED;
    if (go) {
        s_state = WIFI_MGR_CONNECTING;
        s_retries = 0;
        s_auto_round = false;  // after this try fails, look for a saved network again
    }
    unlock();
    if (go) {
        ESP_LOGI(TAG, "retrying after a failed connection");
        esp_wifi_connect();
    }
}

static void retry_later(void)
{
    if (!s_retry_timer) {
        const esp_timer_create_args_t a = {.callback = retry_cb, .name = "wifi_retry"};
        if (esp_timer_create(&a, &s_retry_timer) != ESP_OK) return;
    }
    esp_timer_stop(s_retry_timer);
    esp_timer_start_once(s_retry_timer, s_retry_us);
    ESP_LOGW(TAG, "connection failed: next try in %lld s", (long long)(s_retry_us / 1000000));
    s_retry_us = s_retry_us * 2 > RETRY_MAX_US ? RETRY_MAX_US : s_retry_us * 2;
}

static void retry_reset(void)
{
    s_retry_us = RETRY_FIRST_US;
    if (s_retry_timer) esp_timer_stop(s_retry_timer);
}

static void on_time_sync(struct timeval *tv)
{
    (void)tv;
    s_time_synced = true;
    clock_save_system_time();  // write NTP time into the RTC chip
    ESP_LOGI(TAG, "time synced from NTP");
}

static void start_sntp(void)
{
    static bool started;
    if (started) {
        esp_netif_sntp_start();
        return;
    }
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    cfg.sync_cb = on_time_sync;
    if (esp_netif_sntp_init(&cfg) == ESP_OK) {
        started = true;
    }
}

// Fast reconnect after deep sleep: the access point's channel and BSSID of the last
// connection are kept in RTC memory, so the next connect skips the full scan
// (with the last IP restored by DHCP this saves about a second per wake-up).
RTC_DATA_ATTR static uint8_t s_hint_bssid[6];
RTC_DATA_ATTR static uint8_t s_hint_ch;
RTC_DATA_ATTR static char s_hint_ssid[33];
static bool s_hint_used;

static void apply_hint(wifi_config_t *c, bool on)
{
    if (on) {
        c->sta.channel = s_hint_ch;
        c->sta.bssid_set = true;
        memcpy(c->sta.bssid, s_hint_bssid, 6);
    } else {
        c->sta.channel = 0;
        c->sta.bssid_set = false;
    }
    esp_wifi_set_storage(WIFI_STORAGE_RAM);   // the hint is not saved to flash
    esp_wifi_set_config(WIFI_IF_STA, c);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_STA_START: {
            wifi_config_t c = {0};
            esp_wifi_get_config(WIFI_IF_STA, &c);
            lock();
            if (c.sta.ssid[0]) {
                strlcpy(s_ssid, (const char *)c.sta.ssid, sizeof(s_ssid));
                s_state = WIFI_MGR_CONNECTING;
                s_retries = 0;
                unlock();
                s_hint_used = s_hint_ch && !strcmp(s_hint_ssid, (const char *)c.sta.ssid);
                if (s_hint_used) apply_hint(&c, true);
                esp_wifi_connect();
            } else {
                s_state = WIFI_MGR_IDLE;
                unlock();
            }
            break;
        }
        case WIFI_EVENT_STA_DISCONNECTED: {
            const wifi_event_sta_disconnected_t *d = (const wifi_event_sta_disconnected_t *)data;
            ESP_LOGW(TAG, "disconnected: reason %d, rssi %d", d ? d->reason : -1, d ? d->rssi : 0);
            lock();
            s_ip[0] = 0;
            bool active = s_state == WIFI_MGR_CONNECTING || s_state == WIFI_MGR_CONNECTED;
            bool retry = s_enabled && active && s_retries < 3;
            bool failed = false;
            if (retry) {
                s_retries++;
                s_state = WIFI_MGR_CONNECTING;
            } else if (active) {
                if (s_enabled && auto_scan_start()) {
                    s_state = WIFI_MGR_CONNECTING;  // the scan result picks the next network
                } else {
                    s_state = WIFI_MGR_FAILED;
                    failed = s_enabled;
                }
            }
            unlock();
            if (failed) retry_later();
            if (retry) {
                if (s_hint_used) {  // the remembered AP did not answer: normal scan from now on
                    s_hint_used = false;
                    s_hint_ch = 0;
                    wifi_config_t c = {0};
                    esp_wifi_get_config(WIFI_IF_STA, &c);
                    apply_hint(&c, false);
                }
                esp_wifi_connect();
            }
            break;
        }
        case WIFI_EVENT_SCAN_DONE: {
            uint16_t n = WIFI_MGR_MAX_APS;
            static EXT_RAM_BSS_ATTR wifi_ap_record_t recs[WIFI_MGR_MAX_APS];
            if (esp_wifi_scan_get_ap_records(&n, recs) != ESP_OK) {
                n = 0;
            }
            lock();
            int k = 0;
            for (int i = 0; i < n; i++) {
                if (!recs[i].ssid[0]) {
                    continue;  // hidden network
                }
                bool dup = false;
                for (int j = 0; j < k; j++) {
                    if (!strcmp(s_aps[j].ssid, (const char *)recs[i].ssid)) {
                        dup = true;  // same SSID on several APs: keep the strongest (sorted)
                    }
                }
                if (dup) {
                    continue;
                }
                strlcpy(s_aps[k].ssid, (const char *)recs[i].ssid, sizeof(s_aps[k].ssid));
                s_aps[k].rssi = recs[i].rssi;
                s_aps[k].secure = recs[i].authmode != WIFI_AUTH_OPEN;
                s_aps[k].auth = recs[i].authmode;
                s_aps[k].known = known_find(s_aps[k].ssid) >= 0;
                k++;
            }
            s_ap_count = k;
            // auto-join: the strongest saved network in range (records are sorted by signal)
            bool was_auto = s_auto_scan, join = false;
            wifi_config_t c = {0};
            s_auto_scan = false;
            if (was_auto && s_enabled) {
                for (int i = 0; i < k && !join; i++) {
                    int j = known_find(s_aps[i].ssid);
                    if (j < 0 || !s_known[j].autojoin || !strcmp(s_aps[i].ssid, s_ssid)) continue;
                    strlcpy((char *)c.sta.ssid, s_known[j].ssid, sizeof(c.sta.ssid));
                    strlcpy((char *)c.sta.password, s_known[j].pass, sizeof(c.sta.password));
                    c.sta.threshold.authmode = s_known[j].pass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
                    strlcpy(s_ssid, s_known[j].ssid, sizeof(s_ssid));
                    s_state = WIFI_MGR_CONNECTING;
                    s_retries = 0;
                    join = true;
                }
                if (!join) s_state = WIFI_MGR_FAILED;
            }
            unlock();
            ESP_LOGI(TAG, "scan: %d networks", k);
            if (join) {
                ESP_LOGI(TAG, "auto-join: %s", (const char *)c.sta.ssid);
                s_hint_used = false;
                s_hint_ch = 0;
                esp_wifi_set_storage(WIFI_STORAGE_FLASH);  // the next boot starts with it
                esp_wifi_set_config(WIFI_IF_STA, &c);
                esp_wifi_connect();
            } else if (was_auto && s_enabled) {
                retry_later();
            }
            break;
        }
        default:
            break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        lock();
        esp_ip4addr_ntoa(&e->ip_info.ip, s_ip, sizeof(s_ip));
        s_state = WIFI_MGR_CONNECTED;
        s_retries = 0;
        s_auto_round = false;
        {
            wifi_config_t c = {0};
            wifi_ap_record_t ap = {0};
            esp_wifi_get_config(WIFI_IF_STA, &c);
            esp_wifi_sta_get_ap_info(&ap);
            known_touch(s_ssid, (const char *)c.sta.password, ap.authmode);
        }
        unlock();
        save_later();
        retry_reset();
        ESP_LOGI(TAG, "connected to %s, ip %s%s", s_ssid, s_ip, s_hint_used ? " (fast reconnect)" : "");
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {  // remember the AP for the next wake-up
            memcpy(s_hint_bssid, ap.bssid, 6);
            s_hint_ch = ap.primary;
            strlcpy(s_hint_ssid, s_ssid, sizeof(s_hint_ssid));
        }
        start_sntp();
    }
}

static void init_once(void)
{
    if (s_inited) {
        return;
    }
    s_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(err);
    }
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t e = esp_wifi_init(&cfg);
    if (e != ESP_OK) {
        // e.g. no internal RAM left: keep the watch running without Wi-Fi
        ESP_LOGE(TAG, "Wi-Fi init failed (%s) - Wi-Fi stays off", esp_err_to_name(e));
        return;
    }
    esp_wifi_set_storage(WIFI_STORAGE_FLASH);  // remember the network
    esp_wifi_set_mode(WIFI_MODE_STA);
    known_load();
    if (!s_known_n) {  // first start with saved networks: keep the network the watch already had
        wifi_config_t c = {0};
        if (esp_wifi_get_config(WIFI_IF_STA, &c) == ESP_OK && c.sta.ssid[0]) {
            known_touch((const char *)c.sta.ssid, (const char *)c.sta.password,
                        c.sta.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN);
            save_later();
        }
    }
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    s_inited = true;
}

void wifi_mgr_set_enabled(bool on)
{
    if (on == s_enabled) {
        return;
    }
    s_enabled = on;
    if (on) {
        init_once();
        if (!s_inited) {
            s_enabled = false;
            return;
        }
        lock();
        s_state = WIFI_MGR_IDLE;
        unlock();
        radio_guard_take();  // not while the MCP token is being made with the radio off
        esp_wifi_start();
        radio_guard_give();
        s_started = true;
        esp_wifi_set_ps(s_perf ? WIFI_PS_NONE : WIFI_PS_MIN_MODEM);
    } else if (s_started) {
        retry_reset();
        lock();
        s_state = WIFI_MGR_OFF;
        s_ip[0] = 0;
        unlock();
        esp_netif_sntp_deinit();
        radio_guard_take();
        esp_wifi_stop();
        radio_guard_give();
        s_started = false;
    }
}

bool wifi_mgr_is_enabled(void)
{
    return s_enabled;
}

void wifi_mgr_get_status(wifi_mgr_status_t *st)
{
    memset(st, 0, sizeof(*st));
    if (!s_inited) {
        return;
    }
    lock();
    st->state = s_state;
    strlcpy(st->ssid, s_ssid, sizeof(st->ssid));
    strlcpy(st->ip, s_ip, sizeof(st->ip));
    st->time_synced = s_time_synced;
    unlock();
    if (st->state == WIFI_MGR_CONNECTED) {
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            st->rssi = ap.rssi;
        }
    }
}

void wifi_mgr_scan_start(void)
{
    if (!s_enabled) {
        return;
    }
    lock();
    s_ap_count = -1;
    unlock();
    wifi_scan_config_t sc = {.show_hidden = false};
    if (esp_wifi_scan_start(&sc, false) != ESP_OK) {
        lock();
        s_ap_count = 0;
        unlock();
    }
}

int wifi_mgr_scan_results(wifi_mgr_ap_t *out, int max)
{
    if (!s_inited) {
        return 0;
    }
    lock();
    int n = s_ap_count;
    if (n > max) {
        n = max;
    }
    for (int i = 0; i < n; i++) {
        out[i] = s_aps[i];
    }
    unlock();
    return n;
}

void wifi_mgr_connect(const char *ssid, const char *password)
{
    if (!s_enabled) {
        wifi_mgr_set_enabled(true);
    }
    wifi_config_t c = {0};
    strlcpy((char *)c.sta.ssid, ssid, sizeof(c.sta.ssid));
    strlcpy((char *)c.sta.password, password, sizeof(c.sta.password));
    c.sta.threshold.authmode = password[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    lock();
    strlcpy(s_ssid, ssid, sizeof(s_ssid));
    s_state = WIFI_MGR_CONNECTING;
    s_retries = 0;
    s_auto_round = true;  // the user chose this one: no switching to another saved network
    unlock();
    esp_wifi_disconnect();
    s_hint_used = false;
    s_hint_ch = 0;                             // a new network: no remembered AP
    esp_wifi_set_storage(WIFI_STORAGE_FLASH);  // remember the network (the hint switched to RAM)
    esp_wifi_set_config(WIFI_IF_STA, &c);
    esp_wifi_connect();
}

int wifi_mgr_known_list(wifi_mgr_known_t *out, int max)
{
    if (!s_inited) return 0;
    lock();
    int n = s_known_n < max ? s_known_n : max;
    for (int i = 0; i < n; i++) {
        strlcpy(out[i].ssid, s_known[i].ssid, sizeof(out[i].ssid));
        out[i].auth = s_known[i].auth;
        out[i].autojoin = s_known[i].autojoin;
    }
    unlock();
    return n;
}

bool wifi_mgr_is_known(const char *ssid)
{
    if (!s_inited) return false;
    lock();
    bool k = known_find(ssid) >= 0;
    unlock();
    return k;
}

bool wifi_mgr_connect_known(const char *ssid)
{
    if (!s_inited) return false;
    char pass[65];
    lock();
    int i = known_find(ssid);
    if (i >= 0) strlcpy(pass, s_known[i].pass, sizeof(pass));
    unlock();
    if (i < 0) return false;
    wifi_mgr_connect(ssid, pass);
    memset(pass, 0, sizeof(pass));
    return true;
}

void wifi_mgr_forget(const char *ssid)
{
    if (!s_inited) return;
    lock();
    int i = known_find(ssid);
    if (i >= 0) {
        memmove(&s_known[i], &s_known[i + 1], sizeof(known_t) * (s_known_n - i - 1));
        s_known_n--;
        memset(&s_known[s_known_n], 0, sizeof(known_t));
    }
    bool current = !strcmp(s_ssid, ssid);
    if (current) {
        s_state = s_enabled ? WIFI_MGR_IDLE : WIFI_MGR_OFF;  // no retry on the disconnect
        s_ssid[0] = 0;
        s_ip[0] = 0;
    }
    unlock();
    if (i >= 0) save_later();
    if (current) {
        retry_reset();
        s_hint_used = false;
        s_hint_ch = 0;
        if (s_started) esp_wifi_disconnect();
        wifi_config_t c = {0};  // and out of esp_wifi's own flash storage
        esp_wifi_set_storage(WIFI_STORAGE_FLASH);
        esp_wifi_set_config(WIFI_IF_STA, &c);
    }
    ESP_LOGI(TAG, "forgot %s", ssid);
}

void wifi_mgr_set_autojoin(const char *ssid, bool on)
{
    if (!s_inited) return;
    lock();
    int i = known_find(ssid);
    if (i >= 0) s_known[i].autojoin = on;
    unlock();
    if (i >= 0) save_later();
}

const char *wifi_mgr_auth_str(uint8_t auth)
{
    switch (auth) {
    case WIFI_AUTH_OPEN: return "Open";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA2_PSK: return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/WPA2";
    case WIFI_AUTH_WPA3_PSK: return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
    case WIFI_AUTH_OWE: return "OWE";
    case WIFI_AUTH_WPA2_ENTERPRISE:
    case WIFI_AUTH_WPA3_ENTERPRISE:
    case WIFI_AUTH_WPA2_WPA3_ENTERPRISE: return "Enterprise";
    default: return "Secured";
    }
}

void wifi_mgr_set_performance(bool on)
{
    s_perf = on;
    if (s_started) {
        esp_wifi_set_ps(on ? WIFI_PS_NONE : WIFI_PS_MIN_MODEM);
    }
}

const char *wifi_mgr_state_str(wifi_mgr_state_t s)
{
    switch (s) {
    case WIFI_MGR_IDLE: return "On, not connected";
    case WIFI_MGR_CONNECTING: return "Connecting...";
    case WIFI_MGR_CONNECTED: return "Connected";
    case WIFI_MGR_FAILED: return "Connection failed";
    default: return "Off";
    }
}
