// wrist_wake: deep sleep + wake by wrist gesture for ESP32-S3 watches with a
// QMI8658 accelerometer.
//
//   awake --(app calls wrist_wake_sleep())--> deep sleep, QMI8658 wake-on-motion armed
//   motion interrupt --> ESP boots with nothing else powered on, samples the
//   accelerometer and runs the gesture detector
//     match    -> wrist_wake_start() returns, the app starts its display
//     no match -> straight back to deep sleep; the app code never runs
//   button / timer / power-on -> wrist_wake_start() returns
//
// Typical app_main():
//
//   wrist_wake_config_t cfg = WRIST_WAKE_DEFAULT_CONFIG();
//   cfg.i2c_bus = bsp_i2c_get_handle();
//   cfg.gesture = my_saved_setting;
//   cfg.before_sleep = my_display_off;          // screen, touch, audio off
//   wrist_wake_info_t info;
//   wrist_wake_start(&cfg, &info);              // may never return (rejected wake)
//   ... start display, UI ...
//   if (idle > 15 s) wrist_wake_sleep();        // never returns
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "wrist_gesture.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WRIST_WAKE_REASON_POWER_ON = 0,  // reset, flash, first boot
    WRIST_WAKE_REASON_GESTURE,       // motion matched the selected gesture
    WRIST_WAKE_REASON_BUTTON,        // wake button (ext1)
    WRIST_WAKE_REASON_TIMER,         // cfg.timer_wake_s elapsed
} wrist_wake_reason_t;

typedef void (*wrist_wake_hook_t)(void *ctx);

typedef struct {
    i2c_master_bus_handle_t i2c_bus;  // bus with the QMI8658 (required)
    uint8_t imu_addr;                 // 0x6B (SA0 high) or 0x6A
    gpio_num_t imu_int_gpio;          // QMI8658 INT1, must be an RTC GPIO (0-21 on S3)
    gpio_num_t button_gpio;           // active-low wake button, GPIO_NUM_NC = none
    wrist_gesture_t gesture;          // gesture checked after a motion wake
    uint8_t wom_mg_raise;             // wake-on-motion threshold, raise mode (1-255 mg)
    uint8_t wom_mg_shake;             // wake-on-motion threshold, shake mode
    uint32_t timer_wake_s;            // also wake every N seconds (0 = off)
    bool dump_samples;                // print samples over USB-JTAG after each check
    wrist_wake_hook_t before_sleep;   // called by wrist_wake_sleep() before arming
    void *hook_ctx;
} wrist_wake_config_t;

// Values measured on the Waveshare ESP32-S3-Touch-AMOLED-2.06
#define WRIST_WAKE_DEFAULT_CONFIG() {   \
    .i2c_bus = NULL,                    \
    .imu_addr = 0x6B,                   \
    .imu_int_gpio = GPIO_NUM_21,        \
    .button_gpio = GPIO_NUM_0,          \
    .gesture = WRIST_GESTURE_RAISE,     \
    .wom_mg_raise = 80,                 \
    .wom_mg_shake = 200,                \
    .timer_wake_s = 0,                  \
    .dump_samples = true,               \
    .before_sleep = NULL,               \
    .hook_ctx = NULL,                   \
}

typedef struct {
    wrist_wake_reason_t reason;
    uint32_t decide_ms;      // time the gesture check took (GESTURE only)
    uint32_t first_sample_ms;// boot -> first accelerometer sample (GESTURE only)
    uint32_t accepts;        // gesture wakes accepted since power-on
    uint32_t rejects;        // motion wakes ignored since power-on
    bool imu_ok;
} wrist_wake_info_t;

// Call first thing in app_main(). After a motion wake that does not match the
// gesture it goes back to deep sleep and does not return. Leaves the
// accelerometer sampling so wrist_wake_face_up() works while awake.
esp_err_t wrist_wake_start(const wrist_wake_config_t *cfg, wrist_wake_info_t *info);

// Change the gesture used for the next sleep (persisting it is up to the app).
void wrist_wake_set_gesture(wrist_gesture_t g);
// Which sources wake the watch from deep sleep (default: both). Both off is
// not allowed: the button stays on. Motion off also powers the IMU down.
void wrist_wake_set_sources(bool button, bool motion);

// Face-up component of gravity right now: +1 flat face up, 0 on edge, -1 face down.
float wrist_wake_face_up(void);
// Raw accelerometer (g, sensor axes) while awake, e.g. for a spirit level.
esp_err_t wrist_wake_read_accel(wrist_accel_t *out);

// One-shot timer wake for the next sleep (alarms, reminders): wake after
// `seconds` (0 = none). Combined with cfg.timer_wake_s the earlier one wins.
void wrist_wake_set_next_timer(uint32_t seconds);

// Calls before_sleep, arms wake-on-motion (+ button, + timer) and enters deep
// sleep. Does not return.
void wrist_wake_sleep(void) __attribute__((noreturn));

const char *wrist_wake_reason_str(wrist_wake_reason_t r);

#ifdef __cplusplus
}
#endif
