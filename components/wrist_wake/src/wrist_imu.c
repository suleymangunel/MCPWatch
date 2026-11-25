// QMI8658 helpers. Uses the Waveshare driver for init/reads and talks to the
// registers directly for wake-on-motion, because the driver's
// qmi8658_enable_wake_on_motion() never sends the CTRL9 "write WoM setting"
// command, so the threshold is never applied.
#include "wrist_imu.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "qmi8658.h"

static const char *TAG = "wrist_imu";

#define REG_CTRL1      0x02
#define REG_CTRL7      0x08
#define REG_CTRL9      0x0A
#define REG_CAL1_L     0x0B
#define REG_CAL1_H     0x0C
#define REG_STATUSINT  0x2D
#define REG_STATUS1    0x2F
#define REG_WHO_AM_I   0x00
#define REG_RESET      0x60
#define RESET_CMD      0xB0

#define CTRL1_INT1_EN  0x08
#define CMD_ACK        0x00
#define CMD_WRITE_WOM  0x08
#define STATUSINT_CMD_DONE 0x80

static qmi8658_dev_t s_dev;
static bool s_ok;

static esp_err_t wr(uint8_t reg, uint8_t val)
{
    return qmi8658_write_register(&s_dev, reg, val);
}

static esp_err_t rd(uint8_t reg, uint8_t *val)
{
    return qmi8658_read_register(&s_dev, reg, val, 1);
}

static esp_err_t wait_cmd_done(bool want_set)
{
    for (int i = 0; i < 50; i++) {
        uint8_t st = 0;
        ESP_RETURN_ON_ERROR(rd(REG_STATUSINT, &st), TAG, "statusint");
        if (((st & STATUSINT_CMD_DONE) != 0) == want_set) {
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return ESP_ERR_TIMEOUT;
}

static esp_err_t ctrl9_cmd(uint8_t cmd)
{
    ESP_RETURN_ON_ERROR(wr(REG_CTRL9, cmd), TAG, "ctrl9");
    ESP_RETURN_ON_ERROR(wait_cmd_done(true), TAG, "ctrl9 0x%02x not done", cmd);
    ESP_RETURN_ON_ERROR(wr(REG_CTRL9, CMD_ACK), TAG, "ctrl9 ack");
    return wait_cmd_done(false);
}

esp_err_t wrist_imu_init(i2c_master_bus_handle_t bus, uint8_t addr)
{
    ESP_RETURN_ON_ERROR(qmi8658_init(&s_dev, bus, addr), TAG, "init");
    s_ok = true;
    return ESP_OK;
}

esp_err_t wrist_imu_start_sampling(void)
{
    ESP_RETURN_ON_FALSE(s_ok, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    ESP_RETURN_ON_ERROR(qmi8658_enable_sensors(&s_dev, QMI8658_DISABLE_ALL), TAG, "disable");
    ESP_RETURN_ON_ERROR(qmi8658_set_accel_range(&s_dev, QMI8658_ACCEL_RANGE_8G), TAG, "range");
    ESP_RETURN_ON_ERROR(qmi8658_set_accel_odr(&s_dev, QMI8658_ACCEL_ODR_125HZ), TAG, "odr");
    qmi8658_set_accel_unit_mg(&s_dev, true);
    ESP_RETURN_ON_ERROR(qmi8658_enable_sensors(&s_dev, QMI8658_ENABLE_ACCEL), TAG, "enable");
    // The first ~20 ms after enabling read back as -8 g on all axes (measured):
    // wait, then throw away two samples.
    vTaskDelay(pdMS_TO_TICKS(25));
    for (int i = 0; i < 2; i++) {
        float x, y, z;
        qmi8658_read_accel(&s_dev, &x, &y, &z);
        vTaskDelay(pdMS_TO_TICKS(8));
    }
    return ESP_OK;
}

esp_err_t wrist_imu_read(wrist_accel_t *s)
{
    float x, y, z;
    ESP_RETURN_ON_ERROR(qmi8658_read_accel(&s_dev, &x, &y, &z), TAG, "read");
    s->ax = x / 1000.0f;
    s->ay = y / 1000.0f;
    s->az = z / 1000.0f;
    return ESP_OK;
}

esp_err_t wrist_imu_enable_wom(uint8_t threshold_mg)
{
    ESP_RETURN_ON_FALSE(s_ok, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    ESP_RETURN_ON_ERROR(wr(REG_CTRL7, 0x00), TAG, "disable");
    ESP_RETURN_ON_ERROR(qmi8658_set_accel_range(&s_dev, QMI8658_ACCEL_RANGE_2G), TAG, "range");
    ESP_RETURN_ON_ERROR(qmi8658_set_accel_odr(&s_dev, QMI8658_ACCEL_ODR_LOWPOWER_21HZ), TAG, "odr");
    ESP_RETURN_ON_ERROR(wr(REG_CAL1_L, threshold_mg), TAG, "threshold");
    // [7:6] = 00: interrupt on INT1, initial level 0 (pin toggles on each event)
    ESP_RETURN_ON_ERROR(wr(REG_CAL1_H, WRIST_WOM_BLANKING & 0x3F), TAG, "blanking");
    ESP_RETURN_ON_ERROR(ctrl9_cmd(CMD_WRITE_WOM), TAG, "wom cmd");
    uint8_t c1 = 0;
    ESP_RETURN_ON_ERROR(rd(REG_CTRL1, &c1), TAG, "ctrl1");
    ESP_RETURN_ON_ERROR(wr(REG_CTRL1, c1 | CTRL1_INT1_EN), TAG, "int1 en");
    ESP_RETURN_ON_ERROR(wr(REG_CTRL7, 0x01), TAG, "accel on");
    uint8_t st;
    rd(REG_STATUS1, &st);  // clear any stale event
    ESP_LOGI(TAG, "wake-on-motion armed: %u mg", threshold_mg);
    return ESP_OK;
}

// Soft reset: switching straight from low-power wake-on-motion to normal
// mode leaves the sensor's filters ringing (+-8 g for ~500 ms, measured).
esp_err_t wrist_imu_reset(void)
{
    ESP_RETURN_ON_FALSE(s_ok, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    ESP_RETURN_ON_ERROR(wr(REG_RESET, RESET_CMD), TAG, "reset");
    vTaskDelay(pdMS_TO_TICKS(WRIST_IMU_RESET_WAIT_MS));
    uint8_t who = 0;
    for (int i = 0; i < 10; i++) {
        if (rd(REG_WHO_AM_I, &who) == ESP_OK && who == 0x05) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    ESP_RETURN_ON_FALSE(who == 0x05, ESP_ERR_NOT_FOUND, TAG, "no answer after reset");
    return wr(REG_CTRL1, 0x60);  // address auto-increment, as the driver sets it
}

esp_err_t wrist_imu_disable_wom(void)
{
    ESP_RETURN_ON_FALSE(s_ok, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    ESP_RETURN_ON_ERROR(wr(REG_CTRL7, 0x00), TAG, "disable");
    ESP_RETURN_ON_ERROR(wr(REG_CAL1_L, 0), TAG, "threshold 0");
    ESP_RETURN_ON_ERROR(wr(REG_CAL1_H, 0), TAG, "cal1h");
    ESP_RETURN_ON_ERROR(ctrl9_cmd(CMD_WRITE_WOM), TAG, "wom off");
    uint8_t c1 = 0;
    ESP_RETURN_ON_ERROR(rd(REG_CTRL1, &c1), TAG, "ctrl1");
    return wr(REG_CTRL1, c1 & ~CTRL1_INT1_EN);
}
