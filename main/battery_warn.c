// Low-battery warning, see battery_warn.h.
#include "battery_warn.h"

#include <stdio.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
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

int battery_warn_threshold(void)
{
    if (!settings_get_i32("dev_mode", 0)) return BATTERY_WARN_DEFAULT;  // fixed outside Developer mode
    int t = settings_get_i32("bat_warn", BATTERY_WARN_DEFAULT);
    return (t >= 10 && t <= 90 && t % 10 == 0) ? t : BATTERY_WARN_DEFAULT;
}

int battery_warn_level(void) { return s_magic == 0x5A17 ? s_warned : 100; }

void battery_warn_tick(void)
{
    // Strict rule (2026-11-29): a warning only when the number on the face reaches a level
    // (80, 70, ..., 10) while on battery - never at an in-between number. After USB is
    // unplugged and after a wake-up from deep sleep, the levels above the current number
    // count as passed (no "catch-up" warning such as "21 %"). Only a cold start (power
    // came back after an empty battery) warns at once when below the threshold.
    static bool s_cold, s_first = true, s_was_usb;
    if (s_magic != 0x5A17) {  // RTC memory lost: a real power-up, not a wake-up or a reset
        s_magic = 0x5A17;
        s_warned = 100;
        s_cold = true;
    }
    // The number on the watch face decides (power_status_t.percent): smoothed (held 30 s
    // after a USB change, then 1 point per 30 s, never up on battery), so it passes every
    // number and the warning shows the same number as the face. Checked every 5 s.
    static int64_t s_next;
    int64_t now = esp_timer_get_time();
    if (now < s_next) return;
    s_next = now + 5000000;

    power_status_t p = {0};
    if (power_read(&p) != ESP_OK || !p.battery_present || p.percent < 0) return;
    int warn_1 = battery_warn_threshold();
    if (p.usb_present) {
        s_warned = 100;
        s_was_usb = true;
        return;
    }
    if (p.percent >= warn_1 + 5) s_warned = 100;  // charged well above: start over (+5: no re-arming at a threshold)
    if (s_was_usb || (s_first && !s_cold)) {
        // just unplugged, or the first look after a wake-up: the levels above the number
        // now were passed without us (on USB / asleep) - 75 % -> 80 counts as done, 70 next
        int above = (p.percent / 10 + 1) * 10;
        if (above < s_warned) s_warned = above;
    }
    s_was_usb = false;
    s_first = false;
    if (p.percent > warn_1) return;
    int th = (p.percent + 9) / 10 * 10;  // the level reached: 70 % -> 70 (also 75 % after a cold start -> 80)
    if (th > warn_1) th = warn_1;
    if (th < WARN_2) th = WARN_2;
    if (th >= s_warned) return;  // this level has been warned already
    s_warned = th;
    snprintf(s_msg, sizeof(s_msg), "Battery %d %%. Put the watch on the charger.", p.percent);
    ESP_LOGW(TAG, "%s", s_msg);
    ui_ask_alert(LV_SYMBOL_BATTERY_1 "  Battery", th == WARN_2 ? C_BAD : C_WARN, s_msg, 60);
    queue_notice_later("MCPWatch", s_msg);  // to the Mac now, or when Wi-Fi is back
}
