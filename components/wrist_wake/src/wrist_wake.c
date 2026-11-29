#include "wrist_wake.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "driver/usb_serial_jtag.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "wrist_imu.h"

static const char *TAG = "wrist_wake";

#define MAX_LOG_SAMPLES (WRIST_RAISE_WINDOW_MS * WRIST_SAMPLE_HZ / 1000 + 10)

// Survive deep sleep
RTC_DATA_ATTR static float s_prev_up;  // face-up value when we went to sleep
RTC_DATA_ATTR static uint32_t s_accepts;
RTC_DATA_ATTR static uint32_t s_rejects;

static wrist_wake_config_t s_cfg;
static uint32_t s_next_timer_s;  // one-shot timer wake requested by the app

void wrist_wake_set_next_timer(uint32_t seconds) { s_next_timer_s = seconds; }
static bool s_imu_ok;

const char *wrist_wake_reason_str(wrist_wake_reason_t r)
{
    switch (r) {
    case WRIST_WAKE_REASON_GESTURE: return "gesture";
    case WRIST_WAKE_REASON_BUTTON:  return "button";
    case WRIST_WAKE_REASON_TIMER:   return "timer";
    default:                        return "power on";
    }
}

float wrist_wake_face_up(void)
{
    wrist_accel_t s;
    if (s_imu_ok && wrist_imu_read(&s) == ESP_OK) {
        return wrist_gesture_face_up(s);
    }
    return 0.0f;
}

esp_err_t wrist_wake_read_accel(wrist_accel_t *out)
{
    if (!s_imu_ok) return ESP_ERR_INVALID_STATE;
    return wrist_imu_read(out);
}

void wrist_wake_set_gesture(wrist_gesture_t g)
{
    s_cfg.gesture = g;
}

static bool s_src_button = true, s_src_motion = true;

void wrist_wake_set_sources(bool button, bool motion)
{
    if (!button && !motion) button = true;  // never leave the watch without a way to wake up
    s_src_button = button;
    s_src_motion = motion;
}

static void arm_and_sleep(void) __attribute__((noreturn));
static void arm_and_sleep(void)
{
    // With automatic light sleep the GPIOs get a "sleep" configuration (inputs and pulls
    // off, CONFIG_PM_SLP_DISABLE_GPIO). An explicit sleep set-up for the wake pins is kept
    // as a safeguard; on its own it did NOT fix the deep-sleep wake (2026-11-29) - the fix
    // is in the application's before_sleep hook (light sleep off, wake sources cleared).
    gpio_sleep_set_direction(s_cfg.imu_int_gpio, GPIO_MODE_INPUT);
    gpio_sleep_set_pull_mode(s_cfg.imu_int_gpio, GPIO_FLOATING);  // the QMI8658 drives INT1
    if (s_cfg.button_gpio != GPIO_NUM_NC) {
        gpio_sleep_set_direction(s_cfg.button_gpio, GPIO_MODE_INPUT);
        gpio_sleep_set_pull_mode(s_cfg.button_gpio, GPIO_PULLUP_ONLY);
    }
    if (s_imu_ok && !s_src_motion) {
        wrist_imu_reset();  // motion wake off: sensor powered down while sleeping
    } else if (s_imu_ok) {
        uint8_t mg = s_cfg.gesture == WRIST_GESTURE_RAISE ? s_cfg.wom_mg_raise : s_cfg.wom_mg_shake;
        if (wrist_imu_enable_wom(mg) == ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(5));
            // INT1 toggles on every event: wake on the opposite of the current level
            int level = gpio_get_level(s_cfg.imu_int_gpio);
            rtc_gpio_pullup_dis(s_cfg.imu_int_gpio);
            rtc_gpio_pulldown_dis(s_cfg.imu_int_gpio);
            esp_sleep_enable_ext0_wakeup(s_cfg.imu_int_gpio, !level);
        } else {
            ESP_LOGE(TAG, "wake-on-motion not armed");
        }
    }
    if (s_cfg.button_gpio != GPIO_NUM_NC && (s_src_button || !s_imu_ok)) {  // no IMU: the button must stay
        rtc_gpio_pullup_en(s_cfg.button_gpio);
        rtc_gpio_pulldown_dis(s_cfg.button_gpio);
        esp_sleep_enable_ext1_wakeup_io(1ULL << s_cfg.button_gpio, ESP_EXT1_WAKEUP_ANY_LOW);
    }
    uint32_t t = s_cfg.timer_wake_s;
    if (s_next_timer_s && (!t || s_next_timer_s < t)) t = s_next_timer_s;
    if (t) {
        esp_sleep_enable_timer_wakeup((uint64_t)t * 1000000ULL);
        ESP_LOGI(TAG, "timer wake in %lu s", (unsigned long)t);
    }
    ESP_LOGI(TAG, "deep sleep (prev_up %.2f, accepts %lu, rejects %lu)", s_prev_up,
             (unsigned long)s_accepts, (unsigned long)s_rejects);
    esp_deep_sleep_start();
}

void wrist_wake_sleep(void)
{
    if (s_imu_ok) {
        s_prev_up = wrist_wake_face_up();
    }
    if (s_cfg.before_sleep) {
        s_cfg.before_sleep(s_cfg.hook_ctx);
    }
    arm_and_sleep();
}

static void dump_samples(const wrist_accel_t *log, int n, int64_t first_us)
{
    if (!usb_serial_jtag_is_connected()) {
        return;  // nobody reading: don't stall on the console
    }
    printf("WAKE_SAMPLES first_sample_ms=%lld n=%d\n", first_us / 1000, n);
    for (int i = 0; i < n; i++) {
        printf("S,%d,%.3f,%.3f,%.3f\n", i * 1000 / WRIST_SAMPLE_HZ, log[i].ax, log[i].ay, log[i].az);
    }
    printf("WAKE_SAMPLES_END\n");
}

// Returns only if the gesture matched; otherwise back to deep sleep.
static void check_gesture(wrist_wake_info_t *info)
{
    static wrist_accel_t log[MAX_LOG_SAMPLES];

    wrist_imu_reset();
    wrist_imu_start_sampling();

    wrist_gesture_detector_t d;
    wrist_gesture_init(&d, s_cfg.gesture, s_prev_up);
    wrist_gesture_result_t r = WRIST_GESTURE_PENDING;
    int n = 0;
    int64_t first_us = esp_timer_get_time();
    TickType_t last_wake = xTaskGetTickCount();
    bool button = false;
    while (r == WRIST_GESTURE_PENDING) {
        // Pressing the button also shakes the watch, so the motion interrupt
        // usually wins the race: check the button during the gesture check too
        // (measured: BOOT presses were rejected as "no gesture" and lost).
        if (s_cfg.button_gpio != GPIO_NUM_NC && gpio_get_level(s_cfg.button_gpio) == 0) {
            button = true;
            break;
        }
        wrist_accel_t s;
        if (wrist_imu_read(&s) != ESP_OK) {
            break;
        }
        if (n < MAX_LOG_SAMPLES) {
            log[n] = s;
        }
        n++;
        r = wrist_gesture_feed(&d, s);
        if (r == WRIST_GESTURE_PENDING) {
            vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(1000 / WRIST_SAMPLE_HZ));
        }
    }

    if (button) {
        ESP_LOGI(TAG, "button pressed during the gesture check - waking up");
        info->reason = WRIST_WAKE_REASON_BUTTON;
        return;
    }
    const char *mode = s_cfg.gesture == WRIST_GESTURE_RAISE ? "raise" : "shake";
    int ms = n * 1000 / WRIST_SAMPLE_HZ;
    ESP_LOGI(TAG, "gesture %s: %s after %d ms (prev_up %.2f, min_up %.2f, up %.2f, dev %.2f, "
             "peaks %lu, max_dyn %.2f)",
             mode, r == WRIST_GESTURE_ACCEPT ? "ACCEPT" : "REJECT", ms, s_prev_up,
             d.min_up_before, d.last_mean_up, d.last_dev, (unsigned long)d.peaks, d.max_dyn);
    if (s_cfg.dump_samples) {
        dump_samples(log, n < MAX_LOG_SAMPLES ? n : MAX_LOG_SAMPLES, first_us);
    }

    if (r == WRIST_GESTURE_ACCEPT) {
        s_accepts++;
        info->decide_ms = (uint32_t)ms;
        info->first_sample_ms = (uint32_t)(first_us / 1000);
        return;
    }
    s_rejects++;
    // Lowest quiet orientation seen: if a raise was cut off by the window,
    // the next wake still knows the arm was down.
    float end_up = d.last_mean_up != 0.0f ? d.last_mean_up : wrist_wake_face_up();
    s_prev_up = fminf(d.min_up_before, end_up);
    arm_and_sleep();
}

esp_err_t wrist_wake_start(const wrist_wake_config_t *cfg, wrist_wake_info_t *info)
{
    if (!cfg || !cfg->i2c_bus) {
        return ESP_ERR_INVALID_ARG;
    }
    s_cfg = *cfg;
    wrist_wake_info_t local;
    if (!info) {
        info = &local;
    }
    memset(info, 0, sizeof(*info));

    uint32_t causes = esp_sleep_get_wakeup_causes();
    bool by_motion = causes & (1u << ESP_SLEEP_WAKEUP_EXT0);
    bool by_button = causes & (1u << ESP_SLEEP_WAKEUP_EXT1);
    bool by_timer = causes & (1u << ESP_SLEEP_WAKEUP_TIMER);

    gpio_set_direction(s_cfg.imu_int_gpio, GPIO_MODE_INPUT);
    if (s_cfg.button_gpio != GPIO_NUM_NC) {
        rtc_gpio_deinit(s_cfg.button_gpio);  // back to a digital pin after the ext1 wake
        gpio_set_direction(s_cfg.button_gpio, GPIO_MODE_INPUT);
        gpio_set_pull_mode(s_cfg.button_gpio, GPIO_PULLUP_ONLY);
    }
    s_imu_ok = wrist_imu_init(s_cfg.i2c_bus, s_cfg.imu_addr) == ESP_OK;
    info->imu_ok = s_imu_ok;
    if (!s_imu_ok) {
        ESP_LOGE(TAG, "QMI8658 not found at 0x%02x - only button/timer can wake", s_cfg.imu_addr);
    }

    if (by_motion && s_imu_ok) {
        info->reason = WRIST_WAKE_REASON_GESTURE;
        check_gesture(info);  // returns only on a match (or a button press: reason BUTTON)
    } else {
        if (s_imu_ok) {
            wrist_imu_reset();
            wrist_imu_start_sampling();
        }
        info->reason = by_button ? WRIST_WAKE_REASON_BUTTON
                     : by_timer  ? WRIST_WAKE_REASON_TIMER
                                 : WRIST_WAKE_REASON_POWER_ON;
    }
    info->accepts = s_accepts;
    info->rejects = s_rejects;
    ESP_LOGI(TAG, "woke by %s (accepts %lu, rejects %lu)", wrist_wake_reason_str(info->reason),
             (unsigned long)s_accepts, (unsigned long)s_rejects);
    return ESP_OK;
}
