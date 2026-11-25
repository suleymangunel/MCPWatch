#include "csi_motion.h"

#include <math.h>
#include <string.h>

#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "ping/ping_sock.h"

static const char *TAG = "csi";
#define SC 64                      // sub-carriers used (LLTF)

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static float s_prev[SC];
static bool s_have_prev, s_on;
static double s_acc;
static uint32_t s_n;
static uint8_t s_bssid[6];
static esp_ping_handle_t s_ping;

static float s_ref[SC];
static bool s_have_ref;
static double s_acc_corr;
#define REF_ALPHA 0.05f   // ~1 s reference at 20 frames/s

static void csi_cb(void *ctx, wifi_csi_info_t *info)
{
    (void)ctx;
    if (!info || !info->buf || memcmp(info->mac, s_bssid, 6)) return;  // only frames from our router
    int n = info->len / 2;
    if (n > SC) n = SC;
    int first = info->first_word_invalid ? 2 : 0;
    float amp[SC] = {0}, mean = 0;
    int cnt = 0;
    for (int i = first; i < n; i++) {
        float re = info->buf[2 * i], im = info->buf[2 * i + 1];
        amp[i] = sqrtf(re * re + im * im);
        mean += amp[i];
        cnt++;
    }
    if (cnt < 8 || mean <= 0) return;
    mean /= cnt;
    // old metric: frame-to-frame change (kept for comparison)
    float sd = 0, sa = 0;
    if (s_have_prev) {
        for (int i = first; i < n; i++) { sd += fabsf(amp[i] - s_prev[i]); sa += amp[i]; }
    }
    // new metric: pattern shape vs running reference (gain-independent)
    for (int i = first; i < n; i++) amp[i] /= mean;
    float corr_metric = 0;
    if (s_have_ref) {
        float ma = 0, mr = 0;
        for (int i = first; i < n; i++) { ma += amp[i]; mr += s_ref[i]; }
        ma /= cnt; mr /= cnt;
        float sab = 0, saa = 0, sbb = 0;
        for (int i = first; i < n; i++) {
            float a = amp[i] - ma, b = s_ref[i] - mr;
            sab += a * b; saa += a * a; sbb += b * b;
        }
        float corr = (saa > 0 && sbb > 0) ? sab / sqrtf(saa * sbb) : 1;
        corr_metric = 1.0f - corr;
    }
    taskENTER_CRITICAL(&s_mux);
    if (s_have_prev && sa > 0) s_acc += sd / sa;
    if (s_have_ref) { s_acc_corr += corr_metric; s_n++; }
    for (int i = first; i < n; i++) {
        s_ref[i] = s_have_ref ? s_ref[i] + REF_ALPHA * (amp[i] - s_ref[i]) : amp[i];
        s_prev[i] = amp[i] * mean;
    }
    s_have_ref = true;
    s_have_prev = true;
    taskEXIT_CRITICAL(&s_mux);
}

float csi_motion_take(uint32_t *frames, float *jitter)
{
    taskENTER_CRITICAL(&s_mux);
    double a = s_acc, c = s_acc_corr;
    uint32_t n = s_n;
    s_acc = s_acc_corr = 0;
    s_n = 0;
    taskEXIT_CRITICAL(&s_mux);
    if (frames) *frames = n;
    if (jitter) *jitter = n ? (float)(a / n * 1000.0) : 0;
    return n ? (float)(c / n * 1000.0) : 0.0f;
}

bool csi_motion_start(void)
{
    if (s_on) return true;
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return false;
    memcpy(s_bssid, ap.bssid, 6);

    wifi_csi_config_t cfg = {
        .lltf_en = true,
        .htltf_en = false,
        .stbc_htltf2_en = false,
        .ltf_merge_en = false,
        .channel_filter_en = false,  // keep sub-carriers independent
        .manu_scale = false,
    };
    if (esp_wifi_set_csi_config(&cfg) != ESP_OK || esp_wifi_set_csi_rx_cb(csi_cb, NULL) != ESP_OK ||
        esp_wifi_set_csi(true) != ESP_OK) {
        ESP_LOGE(TAG, "CSI not available");
        return false;
    }
    // traffic: ping the router 20 times a second
    esp_netif_ip_info_t ip;
    esp_netif_get_ip_info(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), &ip);
    esp_ping_config_t pc = ESP_PING_DEFAULT_CONFIG();
    pc.target_addr.type = IPADDR_TYPE_V4;
    pc.target_addr.u_addr.ip4.addr = ip.gw.addr;
    pc.count = ESP_PING_COUNT_INFINITE;
    pc.interval_ms = 50;
    pc.timeout_ms = 1000;
    pc.data_size = 8;
    pc.task_stack_size = 3072;
    esp_ping_callbacks_t cbs = {0};
    if (esp_ping_new_session(&pc, &cbs, &s_ping) == ESP_OK) esp_ping_start(s_ping);
    s_have_prev = false;
    s_have_ref = false;
    s_on = true;
    ESP_LOGI(TAG, "started, router " IPSTR, IP2STR(&ip.gw));
    return true;
}

void csi_motion_stop(void)
{
    if (!s_on) return;
    esp_wifi_set_csi(false);
    if (s_ping) {
        esp_ping_stop(s_ping);
        esp_ping_delete_session(s_ping);
        s_ping = NULL;
    }
    s_on = false;
}
