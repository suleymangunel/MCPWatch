// Private: QMI8658 access used by wrist_wake.
#pragma once

#include <stdint.h>
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "wrist_gesture.h"

#define WRIST_WOM_BLANKING       8    // samples ignored right after arming
#define WRIST_IMU_RESET_WAIT_MS  15

esp_err_t wrist_imu_init(i2c_master_bus_handle_t bus, uint8_t addr);
// soft reset: clears wake-on-motion and the filter ringing (+-8 g for ~500 ms
// if you switch from wake-on-motion straight to normal mode)
esp_err_t wrist_imu_reset(void);
// accelerometer only, 8 g, 125 Hz (gyro off); drops the invalid first samples
esp_err_t wrist_imu_start_sampling(void);
esp_err_t wrist_imu_read(wrist_accel_t *s);
// low-power accelerometer + wake-on-motion interrupt on INT1 (pin toggles per event)
esp_err_t wrist_imu_enable_wom(uint8_t threshold_mg);
esp_err_t wrist_imu_disable_wom(void);
