// MCPWatch - Waveshare ESP32-S3-Touch-AMOLED-2.06
//
// Sleep/wake comes from the wrist_wake component
// (components/wrist_wake): deep sleep with raise-to-wake.
// This file only adds the board's display and the watch UI.
#include <stdio.h>

#include "bsp/esp-bsp.h"
#include "clock.h"
#include "display.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_sleep.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "battery_warn.h"
#include "crash_report.h"
#include "battery_log.h"
#include "ble.h"
#include "buddy.h"
#include "power.h"
#include "settings.h"
#include "storage.h"
#include "ui_files.h"
#include "ui_walkie.h"
#include "esp_attr.h"
#include "alert.h"
#include "screenshot.h"
#include "ui_level.h"
#include "ui_time.h"
#include "file_server.h"
#include "mcp_server.h"
#include "ui_ask.h"
#include "ui_charge.h"
#include "queue_client.h"
#include "directives_face.h"
#include "driver/gpio.h"
#include "timekeeper.h"
#include <time.h>
#include "version.h"
#include "wifi_mgr.h"
#include "ui.h"
#include "wrist_wake.h"

static const char *TAG = "watch";

static char s_wake_info[160];
static bool s_display_on;
static volatile bool s_sleep_requested;

#define EVENT_STAY_AWAKE_S 60   // closer than this: stay awake (screen off) instead of sleeping

// Deep sleep with a timer wake for the next alarm / timer / reminder. The ESP
// sleep timer can drift a few %, so wake EARLY, re-read the RTC chip and
// sleep again for the rest; the last minute is spent awake.
RTC_DATA_ATTR static bool s_wake_for_queue;  // the timer was set for a message check

// MCP "Sleep between checks": wake by timer for the next check, unless the battery
// is low and the watch is not on USB
static int64_t queue_wake_in(int64_t now)
{
    int64_t q = queue_next_check_in(now);
    if (q < 0) return -1;
    power_status_t p = {0};
    if (power_read(&p) == ESP_OK && p.battery_present && !p.usb_present && p.percent_now >= 0 && p.percent_now < 20) {
        ESP_LOGI(TAG, "battery %d %%: no timed message checks", p.percent_now);
        return -1;
    }
    return q;
}

static void sleep_until_next_event(void)
{
    int64_t now = time(NULL);
    tk_event_t ev = tk_next_event(now);
    uint32_t wake = 0;
    if (ev.kind != TK_EV_NONE) {
        int64_t d = ev.when - now;
        if (d > 600) wake = (uint32_t)(d * 95 / 100);
        else if (d > EVENT_STAY_AWAKE_S) wake = (uint32_t)(d - 30);
        else wake = 1;
    }
    int64_t q = queue_wake_in(now);  // a message check comes first?
    s_wake_for_queue = q > 0 && (wake == 0 || q < wake);
    if (s_wake_for_queue) wake = (uint32_t)q;
    ESP_LOGI(TAG, "deep sleep, timer %lu s (%s); message check in %lld s (every %d min, sleep %d)",
             (unsigned long)wake, s_wake_for_queue ? "message check" : wake ? "alarm" : "none", (long long)q,
             queue_interval(), (int)settings_get_i32("q_sleep", 0));
    wrist_wake_set_next_timer(wake);
    wrist_wake_sleep();
}

// MCP switched on (and Wi-Fi allowed): never deep sleep, only the screen goes
// dark - Claude must be able to reach the watch at any time. Uses the switch,
// not "running", so a Wi-Fi drop or the seconds before it connects do not
// put the watch to sleep.
static bool mcp_keep_awake(void) { return mcp_enabled() && settings_get_wifi(); }

static bool event_soon(void)
{
    int64_t in = ui_time_next_event_in();
    return in >= 0 && in <= EVENT_STAY_AWAKE_S;
}

// Bluetooth on kept the watch awake for good (screen dark) so that Claude Desktop could
// reach it. Settings > Bluetooth > "Sleep without Claude Desktop": after that many minutes with no
// Claude Desktop link (no Bluetooth connection, no Hardware Buddy heartbeat) the watch may
// deep-sleep; 0 = never (always awake while Bluetooth is on). The time counts from the
// last link, or from the start of this wake-up.
static bool ble_keeps_awake(void)
{
    if (!ble_is_enabled()) return false;
    static int64_t s_last_link;
    int64_t now = esp_timer_get_time();
    if (!s_last_link || ble_connected() || buddy_linked()) s_last_link = now;
    int min = settings_get_i32("bt_idle", 2);
    if (min <= 0) return true;
    return now - s_last_link < (int64_t)min * 60 * 1000000;
}

static void before_sleep(void *ctx)
{
    (void)ctx;
    storage_unmount_all();  // flush FAT before power goes down
    if (s_display_on) {
        display_sleep();
        s_display_on = false;
    }
    // Automatic light sleep leaves its own wake-up / pad set-up behind, and with it the
    // BOOT button needed several presses and movement never woke the watch from deep sleep
    // (2026-11-29). Switch light sleep off and clear every wake source; wrist_wake then
    // arms only the ones deep sleep needs (button, motion, timer).
    esp_pm_config_t pm = {.max_freq_mhz = 240, .min_freq_mhz = 240, .light_sleep_enable = false};
    esp_pm_configure(&pm);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
}

// Called from the LVGL task (display lock held): only set a flag, the main
// loop does the actual sleep.
static void sleep_button_cb(void)
{
    s_sleep_requested = true;
}

// BOOT pressed while awake = deep sleep. Acts on release (the button is also
// the ext1 wake source: sleeping while it is held would wake at once), and
// only after it was seen released first (the press that woke the watch).
#define SHOT_HOLD_MS 2000  // BOOT held this long: screenshot instead of sleep

static void boot_button_task(void *arg)
{
    (void)arg;
    int high_ms = 0, low_ms = 0;
    bool armed = false, shot = false;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(20));
        bool low = gpio_get_level(GPIO_NUM_0) == 0;
        if (!low) {
            // short press (released before 2 s) = deep sleep; after a screenshot: nothing
            if (armed && !shot && low_ms >= 40 && !ui_files_block_timer() && !ui_time_ringing() &&
                !ui_ask_active()) {
                ESP_LOGI(TAG, "BOOT pressed: deep sleep");
                s_sleep_requested = true;
            }
            low_ms = 0;
            shot = false;
            if ((high_ms += 20) >= 300) armed = true;
        } else {
            high_ms = 0;
            low_ms += 20;
            if (armed && !shot && low_ms >= SHOT_HOLD_MS) {  // held 2 s: screenshot
                shot = true;
                ESP_LOGI(TAG, "BOOT held: screenshot");
                screenshot_take();
            }
        }
    }
}

void app_main(void)
{
    // the vibration motor (GPIO18, high = on) keeps its level through a software reset:
    // a crash while it vibrated left it running after the restart
    gpio_reset_pin(GPIO_NUM_18);
    gpio_set_direction(GPIO_NUM_18, GPIO_MODE_OUTPUT);
    gpio_set_level(GPIO_NUM_18, 0);
    // power management: 240 MHz when needed, 80 MHz when idle, automatic light sleep
    // between events. The UI holds a CPU_FREQ_MAX lock while the screen is lit
    // (ui_screen_on/off), so drawing stays fast; drivers (SPI, I2S, SD, Wi-Fi, BLE)
    // take their own locks.
#ifdef CONFIG_FREERTOS_USE_TICKLESS_IDLE
    esp_pm_config_t pm = {.max_freq_mhz = 240, .min_freq_mhz = 80, .light_sleep_enable = true};
#else  // without tickless idle (CONFIG_FREERTOS_USE_TICKLESS_IDLE off): frequency scaling only
    esp_pm_config_t pm = {.max_freq_mhz = 240, .min_freq_mhz = 80, .light_sleep_enable = false};
#endif
    esp_err_t pe = esp_pm_configure(&pm);
    if (pe != ESP_OK) ESP_LOGW(TAG, "power management: %s", esp_err_to_name(pe));
    settings_load();
    alert_init();  // the speaker semaphore, before any task can play a sound
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();

    wrist_wake_config_t cfg = WRIST_WAKE_DEFAULT_CONFIG();
    cfg.i2c_bus = bus;
    cfg.gesture = settings_get_gesture();
    cfg.before_sleep = before_sleep;
    wrist_wake_info_t info;
    wrist_wake_start(&cfg, &info);  // a rejected motion wake never gets past here
    // Settings > Wake Up: BOOT button and/or movement (applied when going to sleep)
    wrist_wake_set_sources(settings_get_i32("wk_btn", 1), settings_get_i32("wk_mot", 1));

    if (info.reason == WRIST_WAKE_REASON_GESTURE) {
        snprintf(s_wake_info, sizeof(s_wake_info),
                 "Woke by %s after %lu ms (boot %lu ms)\naccepted %lu / ignored %lu",
                 cfg.gesture == WRIST_GESTURE_RAISE ? "raise" : "shake",
                 (unsigned long)info.decide_ms, (unsigned long)info.first_sample_ms,
                 (unsigned long)info.accepts, (unsigned long)info.rejects);
    } else {
        snprintf(s_wake_info, sizeof(s_wake_info), "Woke by %s\naccepted %lu / ignored %lu",
                 wrist_wake_reason_str(info.reason), (unsigned long)info.accepts,
                 (unsigned long)info.rejects);
    }

    clock_init(bus);
    tk_init();
    // timed wake-up for a message check (not for an alarm due now): silent, screen dark
    bool silent = info.reason == WRIST_WAKE_REASON_TIMER && s_wake_for_queue && !event_soon();
    s_wake_for_queue = false;
    int64_t silent_start = esp_timer_get_time();
    if (info.reason == WRIST_WAKE_REASON_TIMER && !event_soon() && !silent) {
        // woke early for an alarm that is still far away: back to sleep without the display
        sleep_until_next_event();
    }
    if (power_init(bus) != ESP_OK) {
        ESP_LOGE(TAG, "AXP2101 not available - no battery info");
    } else {
        ui_charge_apply_saved();  // Charge app: Normal / Limit / Off
    }
    ESP_LOGI(TAG, "%s %s", FW_NAME, FW_VERSION);
    crash_report_boot(!silent);  // after a crash: when and on which version; the summary in the log (watch://crash)

    if (!display_start(info.reason == WRIST_WAKE_REASON_TIMER)) {
        ESP_LOGE(TAG, "display init failed");
        wrist_wake_sleep();
    }
    s_display_on = true;
    bsp_display_lock(0);
    ui_init(s_wake_info, sleep_button_cb);
    if (info.reason == WRIST_WAKE_REASON_TIMER) {
        // woke by the timer (alarm or a silent message check): straight to dark, the
        // backlight never comes on (it used to flash for a moment); the ring screen or
        // a question turns the display on
        ui_screen_off();
    } else {
        bsp_display_brightness_set(settings_get_brightness());  // still under the lock (see display_sleep)
    }
    bsp_display_unlock();
    if (silent) ESP_LOGI(TAG, "timed wake-up: silent message check");

    // radios only while the screen is on; deep sleep switches them off
    // Wi-Fi starts when the watch face has typed its "7:WIFI" line (queue_gate_wifi)
    queue_init();  // MCP option: every wake-up connect Wi-Fi and look for Claude's questions
    // woke by itself for an alarm / timer / reminder (not by BOOT or the wrist) while the
    // timed checks are on: no message check now; only wake-ups the user makes check
    if (info.reason == WRIST_WAKE_REASON_TIMER && !silent && queue_sleep_enabled()) {
        ESP_LOGI(TAG, "woke for an alarm: no message check this time");
        queue_suppress_auto(true);
    }
    if (silent) {  // message check only: open the gates the watch face would open
        queue_set_silent(true);
        wifi_mgr_set_enabled(true);  // also when "Check on every wake-up" is off
        queue_gate_wifi();
        queue_gate_mcp();
    }
    // Bluetooth starts after Wi-Fi has joined (or is not wanted / gave up): the two share
    // the radio, and with Bluetooth up the Wi-Fi association and WPA handshake time out
    bool bt_pending = settings_get_bt();
    int64_t bt_wait_from = esp_timer_get_time();

    // stack in PSRAM; big: renders the screenshot (LVGL) and writes the SD
    if (xTaskCreateWithCaps(boot_button_task, "bootbtn", 7168, NULL, 3, NULL, MALLOC_CAP_SPIRAM) != pdPASS)
        ESP_LOGE(TAG, "no memory for the BOOT button task: BOOT does not sleep or take screenshots");
    while (true) {
        mcp_tick();  // MCP server follows its switch and Wi-Fi
        {   // low-battery warning: it keeps its own timing (looks every 5 s)
            battery_warn_tick();
        }
        battery_log_tick(info.reason);  // the battery measurement (watch://battery-log), with what woke the watch
        static int64_t mem_t;  // internal RAM (Wi-Fi + Bluetooth need it): debug log every 10 s
        if (esp_timer_get_time() - mem_t > 10000000) {
            mem_t = esp_timer_get_time();
            ESP_LOGD(TAG, "internal RAM free %u, largest %u, min %u; DMA free %u",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
        }
        if (bt_pending) {
            wifi_mgr_status_t ws;
            wifi_mgr_get_status(&ws);
            bool wifi_settled = !settings_get_wifi() || ws.state == WIFI_MGR_CONNECTED ||
                                ws.state == WIFI_MGR_FAILED || ws.state == WIFI_MGR_IDLE;
            if (wifi_settled || esp_timer_get_time() - bt_wait_from > 30000000) {  // 30 s at most
                bt_pending = false;
                if (settings_get_bt()) ble_set_enabled(true);
            }
        }
        float up = wrist_wake_face_up();
        bool sleep_now = s_sleep_requested;
        if (silent) {
            if (ui_ask_active() || !ui_screen_is_off()) {
                silent = false;  // a question came (or the wrist was raised): a normal wake-up from here
                queue_set_silent(false);
            } else if (!queue_busy() && !alert_sys_busy()) {  // let a Morse call finish
                ESP_LOGI(TAG, "silent check done in %lld ms: back to sleep",
                         (long long)((esp_timer_get_time() - silent_start) / 1000));
                sleep_now = true;
            }
        }
        if (bsp_display_lock(100)) {
            ui_tick(up);
            if (ui_files_block_timer() || ui_level_active() || ui_time_ringing() || ui_ask_active() ||
                (queue_busy() && !silent) || (dir_typing() && !silent)) {
                // formatting: no screen-off, no sleep; show the progress
                if (ui_screen_is_off()) ui_screen_on();
                lv_display_trigger_activity(NULL);
            } else if (!silent && lv_display_get_inactive_time(NULL) > settings_get_sleep_s() * 1000u) {
                if (ui_files_keep_awake() || ui_walkie_active() || event_soon() || mcp_keep_awake() ||
                    file_server_running() || ble_keeps_awake()) {  // web server users (Files, Walkie, MCP) and
                                                                    // Bluetooth (Claude Desktop): no deep sleep
                    ui_screen_off();  // web server / long job keeps running, only the screen goes dark
                } else {
                    sleep_now = true;
                }
            }
            bsp_display_unlock();
        }
        if (sleep_now) {
            if (event_soon() || mcp_keep_awake() || (queue_busy() && !silent) || file_server_running() ||
                ble_keeps_awake()) {
                bsp_display_lock(0);
                ui_screen_off();  // alarm under a minute away, or MCP on: stay awake, screen dark
                bsp_display_unlock();
                s_sleep_requested = false;
            } else {
                sleep_until_next_event();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}
