// Battery log, see battery_log.h. One NVS blob (~770 bytes) rewritten per record: 96 writes a day with the
// 15-minute timed checks, well within what NVS wear-levelling is made for.
#include "battery_log.h"

#include <string.h>
#include <time.h>

#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs.h"
#include "power.h"
#include "settings.h"

static const char *TAG = "batlog";

#define FIRST_US (2 * 1000000LL)          // after the start of a wake-up: the first readings have settled
#define EVERY_US (15 * 60 * 1000000LL)    // while the watch stays awake

typedef struct {
    uint8_t head, n, pad[2];
    battery_log_rec_t r[BATTERY_LOG_N];
} log_t;

static bool load(log_t *l)
{
    nvs_handle_t h;
    size_t len = sizeof(*l);
    memset(l, 0, sizeof(*l));
    if (nvs_open(SETTINGS_NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;
    bool ok = nvs_get_blob(h, "bat_log", l, &len) == ESP_OK && len == sizeof(*l) && l->head < BATTERY_LOG_N &&
              l->n <= BATTERY_LOG_N;
    nvs_close(h);
    if (!ok) memset(l, 0, sizeof(*l));
    return ok;
}

static int reset_code(void)  // BATTERY_LOG_RESET values
{
    switch (esp_reset_reason()) {
    case ESP_RST_DEEPSLEEP: return 0;
    case ESP_RST_POWERON: return 1;
    case ESP_RST_SW: return 2;
    case ESP_RST_PANIC: return 3;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return 4;
    case ESP_RST_BROWNOUT: return 5;
    case ESP_RST_USB: return 6;
    default: return 7;
    }
}

static void add(int wake, bool first)
{
    bool timed = first && wake == 3;  // WRIST_WAKE_REASON_TIMER, the wake-up's own record (later ones: still awake)
    power_status_t p = {0};
    if (power_read_fresh(&p) != ESP_OK || !p.battery_present) return;
    time_t now = time(NULL);
    if (now < 1735689600) return;  // the clock is not set yet (before 2025): a record would be useless
    static log_t l;  // ~770 bytes: not on the main task's stack
    load(&l);
    battery_log_rec_t *r = &l.r[l.head];
    r->t = (uint32_t)now;
    r->mv = p.battery_mv;
    r->pct = (int8_t)p.percent_now;
    r->flags = (p.usb_present ? BATTERY_LOG_USB : 0) | (p.charging ? BATTERY_LOG_CHARGING : 0) |
               (timed ? BATTERY_LOG_TIMED : 0) | (wake & 3) << 3 | reset_code() << 5;
    l.head = (l.head + 1) % BATTERY_LOG_N;
    if (l.n < BATTERY_LOG_N) l.n++;
    nvs_handle_t h;
    if (nvs_open(SETTINGS_NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "bat_log", &l, sizeof(l));
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "%d %% %u mV%s%s, wake %d, reset %d (%d records)", p.percent_now, p.battery_mv,
             p.usb_present ? " usb" : "", timed ? " timed" : "", wake, reset_code(), l.n);
}

void battery_log_tick(int wake_reason)
{
    static int64_t next = FIRST_US;
    static bool first = true;
    int64_t now = esp_timer_get_time();
    if (now < next) return;
    next = now + EVERY_US;
    add(wake_reason, first);
    first = false;
}

int battery_log_read(battery_log_rec_t *out, int max)
{
    static log_t l;  // only the web server task reads (MCP resource)
    load(&l);
    int n = l.n < max ? l.n : max;
    int first = (l.head - l.n + BATTERY_LOG_N) % BATTERY_LOG_N;  // oldest
    for (int i = 0; i < n; i++) out[i] = l.r[(first + i) % BATTERY_LOG_N];
    return n;
}
