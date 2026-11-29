#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    POWER_CHG_NONE = 0,   // not charging
    POWER_CHG_TRICKLE,
    POWER_CHG_PRE,
    POWER_CHG_CC,         // constant current
    POWER_CHG_CV,         // constant voltage
    POWER_CHG_DONE,
} power_charge_stage_t;

typedef struct {
    bool battery_present;
    int percent;              // 0-100 for display: follows percent_now slowly (1 point per 30 s,
                              // held 30 s after USB is plugged in or out), -1 unknown
    int percent_now;          // 0-100 from the voltage (calmest sample of the last 10 s), -1 unknown
    int gauge_percent;        // the PMIC fuel gauge (resets to 100 when the charger says "done", even at the Limit)
    uint16_t battery_mv;
    bool usb_present;
    uint16_t usb_mv;
    uint16_t system_mv;
    bool charging;
    power_charge_stage_t stage;
    float pmu_temp_c;
    uint16_t charge_target_mv;  // charger stop voltage read back from the PMIC (0 unknown)
    bool charger_enabled;       // battery charger switched on in the PMIC
    uint16_t charge_ma;         // REG 62: constant charge current
    uint16_t end_ma;            // REG 63: end-of-charge current (0 = termination off)
} power_status_t;

// AXP2101 on the shared I2C bus. Rail voltages are left as the board set them;
// only the battery charging mode can be changed (Charge app).
esp_err_t power_init(i2c_master_bus_handle_t bus);
// The last reading, at most ~2 s old (shared by the face, the UI, Bluetooth, MCP):
// the PMIC is read over I2C at most every 2 s.
esp_err_t power_read(power_status_t *st);
// A new reading now (the low-battery warning confirms a level with these).
esp_err_t power_read_fresh(power_status_t *st);
const char *power_stage_str(power_charge_stage_t s);

typedef enum {
    POWER_CHARGE_NORMAL = 0,  // charge to 4.2 V (100 %)
    POWER_CHARGE_LIMIT,       // charge to 4.0 V (~80 %): easier on the battery when often on USB
    POWER_CHARGE_OFF,         // no charging: runs from USB, the battery stays where it is
} power_charge_mode_t;
// Write the mode to the PMIC (kept while the watch sleeps; set again at every start)
esp_err_t power_set_charge_mode(power_charge_mode_t m);
power_charge_mode_t power_get_charge_mode(void);  // the mode in use (no NVS read)
// Note (measured): after a charge ends the AXP2101 starts again only when the
// battery falls ~100 mV below the stop voltage; toggling the charger does not
// change that. With Limit (4.0 V) the battery stays between ~3.9 and 4.0 V.

#ifdef __cplusplus
}
#endif
