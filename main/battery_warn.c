// Low-battery warning, see battery_warn.h.
#include "battery_warn.h"

#include <stdio.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "power.h"
#include "queue_client.h"
#include "settings.h"
#include "ui_ask.h"
#include "ui_common.h"

static const char *TAG = "battery";

#define WARN_2 10  // the lowest level (red)

RTC_NOINIT_ATTR static int s_warned;  // lowest threshold warned (100 = none); kept in deep sleep
RTC_NOINIT_ATTR static int s_magic;   // RTC_NOINIT: garbage after power-up, so check a marker

static char s_msg[96];

static void notice_task(void *arg)
{
    (void)arg;
    queue_post_notice("MCPWatch", s_msg);  // best effort: no Wi-Fi / no Mac = only the watch warns
    vTaskDelete(NULL);
}

int battery_warn_threshold(void)
{
    if (!settings_get_i32("dev_mode", 0)) return BATTERY_WARN_DEFAULT;  // fixed outside Developer mode
    int t = settings_get_i32("bat_warn", BATTERY_WARN_DEFAULT);
    return (t >= 10 && t <= 90 && t % 10 == 0) ? t : BATTERY_WARN_DEFAULT;
}

int battery_warn_level(void) { return s_magic == 0x5A17 ? s_warned : 100; }

void battery_warn_tick(void)
{
    if (s_magic != 0x5A17) {
        s_magic = 0x5A17;
        s_warned = 100;
    }
    power_status_t p = {0};
    if (power_read(&p) != ESP_OK || !p.battery_present || p.percent < 0) return;
    int warn_1 = battery_warn_threshold();
    if (p.usb_present || p.percent >= warn_1 + 5) {  // +5: the reading wobbles a few % around a threshold
        s_warned = 100;
        return;
    }
    // the threshold and every 10 % below it: 80 -> 80, 70, ..., 10. The level just above
    // the reading: 79 % -> 80, 69 % -> 70, 5 % -> 10
    if (p.percent >= warn_1) return;
    int th = (p.percent / 10 + 1) * 10;
    if (th > warn_1) th = warn_1;
    if (th >= s_warned) return;  // this level has been warned already
    s_warned = th;
    snprintf(s_msg, sizeof(s_msg), "Battery %d %%. Put the watch on the charger.", p.percent);
    ESP_LOGW(TAG, "%s", s_msg);
    ui_ask_alert(LV_SYMBOL_BATTERY_1 "  Battery", th == WARN_2 ? C_BAD : C_WARN, s_msg, 60);
    xTaskCreate(notice_task, "bat_notice", 4096, NULL, 3, NULL);
}
