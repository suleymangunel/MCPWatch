#define XPOWERS_CHIP_AXP2101
#include "esp_attr.h"
#include "power.h"

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "XPowersLib.h"
#include "esp_log.h"

static const char *TAG = "power";
static XPowersPMU s_pmu;
static i2c_master_dev_handle_t s_dev;
static bool s_ok;
static SemaphoreHandle_t s_read_lock;  // power_read() from several tasks (UI, BLE, MCP, main)
static power_charge_mode_t s_mode;  // last mode written (power_set_charge_mode)

static int reg_read(uint8_t addr, uint8_t reg, uint8_t *data, uint8_t len)
{
    (void)addr;
    return i2c_master_transmit_receive(s_dev, &reg, 1, data, len, 100) == ESP_OK ? 0 : -1;
}

static int reg_write(uint8_t addr, uint8_t reg, uint8_t *data, uint8_t len)
{
    (void)addr;
    uint8_t buf[16];
    if (len > sizeof(buf) - 1) {
        return -1;
    }
    buf[0] = reg;
    for (int i = 0; i < len; i++) {
        buf[i + 1] = data[i];
    }
    return i2c_master_transmit(s_dev, buf, len + 1, 100) == ESP_OK ? 0 : -1;
}

esp_err_t power_init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address = AXP2101_SLAVE_ADDRESS;
    cfg.scl_speed_hz = 400000;
    if (i2c_master_bus_add_device(bus, &cfg, &s_dev) != ESP_OK) {
        return ESP_FAIL;
    }
    if (!s_pmu.begin(AXP2101_SLAVE_ADDRESS, reg_read, reg_write)) {
        ESP_LOGE(TAG, "AXP2101 not found");
        return ESP_ERR_NOT_FOUND;
    }
    // ADC channels only - no rail or charger changes
    s_pmu.enableBattDetection();
    s_pmu.enableBattVoltageMeasure();
    s_pmu.enableVbusVoltageMeasure();
    s_pmu.enableSystemVoltageMeasure();
    s_pmu.enableTemperatureMeasure();
    s_read_lock = xSemaphoreCreateMutex();
    s_ok = true;
    ESP_LOGI(TAG, "AXP2101 ok, battery %d%%", s_pmu.getBatteryPercent());
    return ESP_OK;
}

// Charge from the voltage: the PMIC gauge jumps to 100 % when the charger
// reports "done", which with Limit happens at 4.0 V (~80 %). Measured on the
// watch: 4010 mV on battery read 98-99 % on the gauge, 4040 mV on USB.
// Resting Li-ion curve (4.2 V full), linear between the points; the reading is
// smoothed because it moves with the load (4002..4020 mV seconds apart).
static int curve(float v);
extern "C" bool ui_screen_is_off(void);  // ui.c: the screen is dark (less load on the battery)

static int volt_percent(uint16_t mv, bool charging, bool usb)
{
    // curve(): top re-measured on this watch - after a full charge (4.2 V, "done") the
    // cell rests at 4111-4127 mV -> 100 %; the lower part is the usual Li-ion curve
    //
    // Calm-moment reading: load spikes (Wi-Fi TX, display refresh) only ever pull the
    // battery voltage DOWN, so the highest sample of the last 10 s is the voltage at
    // the calmest moment. On a USB plug / unplug the value is held for 5 s while the
    // history restarts, so the new state settles before it is shown.
    #define CALM_N 64
    static EXT_RAM_BSS_ATTR struct { int64_t t; float v; } hist[CALM_N];
    static int head, count;
    static bool last_usb, have_usb;
    static int64_t hold_until;
    static int shown = -1;
    int64_t now = esp_timer_get_time();

    float v = mv - (charging ? 35 : 0);  // reads ~35 mV high only while being charged
    if (!usb) {
        // On battery the load pulls the voltage down; on USB the battery rests. Measured
        // 2026-11-29 at ~52 %: 3809 mV resting (USB, charging off) vs 3735-3785 mV on
        // battery with the screen on, Wi-Fi and Bluetooth running -> ~60 mV with the
        // screen on (the old 37 mV, measured at ~90 % on 2026-11-20, was too little), about
        // half with the screen dark. Fades out from 20 % to 5 %: near empty the reading
        // stays cautious.
        float load = ui_screen_is_off() ? 30.0f : 60.0f;
        float f = (curve(v) - 5) / 15.0f;
        v += load * (f < 0 ? 0 : f > 1 ? 1 : f);
    }
    if (have_usb && usb != last_usb) {  // plugged in / out: restart, hold the shown value
        count = 0;
        hold_until = now + 5000000;
    }
    last_usb = usb;
    have_usb = true;
    hist[head] = {now, v};
    head = (head + 1) % CALM_N;
    if (count < CALM_N) count++;
    if (now < hold_until && shown >= 0) return shown;

    float best = 0;
    for (int i = 0; i < count; i++) {
        const auto &h = hist[(head - 1 - i + CALM_N) % CALM_N];
        if (now - h.t > 10000000) break;   // last 10 s only
        if (h.v > best) best = h.v;
    }
    shown = curve(best);
    return shown;
}

static int curve(float avg)
{
    static const uint16_t V[] = {3300, 3600, 3680, 3720, 3760, 3800, 3850, 3900, 3970, 4050, 4120};
    static const uint8_t P[] = {0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
    if (avg <= V[0]) return 0;
    if (avg >= V[10]) return 100;
    int i = 0;
    while (avg > V[i + 1]) i++;
    return (int)(P[i] + (P[i + 1] - P[i]) * (avg - V[i]) / (V[i + 1] - V[i]) + 0.5f);
}

static esp_err_t read_now(power_status_t *st)
{
    if (!s_ok) {
        return ESP_ERR_INVALID_STATE;
    }
    st->battery_present = s_pmu.isBatteryConnect();
    st->gauge_percent = st->battery_present ? s_pmu.getBatteryPercent() : -1;
    st->battery_mv = st->battery_present ? s_pmu.getBattVoltage() : 0;
    st->usb_present = s_pmu.isVbusIn();
    st->percent = -1;  // set below, after the charge state is known
    st->percent_now = -1;
    st->usb_mv = st->usb_present ? s_pmu.getVbusVoltage() : 0;
    st->system_mv = s_pmu.getSystemVoltage();
    st->charging = s_pmu.isCharging();
    switch (s_pmu.getChargerStatus()) {
    case XPOWERS_AXP2101_CHG_TRI_STATE: st->stage = POWER_CHG_TRICKLE; break;
    case XPOWERS_AXP2101_CHG_PRE_STATE: st->stage = POWER_CHG_PRE; break;
    case XPOWERS_AXP2101_CHG_CC_STATE:  st->stage = POWER_CHG_CC; break;
    case XPOWERS_AXP2101_CHG_CV_STATE:  st->stage = POWER_CHG_CV; break;
    case XPOWERS_AXP2101_CHG_DONE_STATE: st->stage = POWER_CHG_DONE; break;
    default: st->stage = POWER_CHG_NONE; break;
    }
    // isCharging() alone missed real charging on this watch (the percentage rose
    // while it said "no"): a charge stage counts as charging too
    if (st->usb_present && (st->stage == POWER_CHG_TRICKLE || st->stage == POWER_CHG_PRE ||
                            st->stage == POWER_CHG_CC || st->stage == POWER_CHG_CV)) {
        st->charging = true;
    }
    if (st->battery_present) {
        st->percent_now = volt_percent(st->battery_mv, st->charging, st->usb_present);
    }
    st->pmu_temp_c = s_pmu.getTemperature();
    static const uint16_t tgt[] = {0, 4000, 4100, 4200, 4350, 4400};
    uint8_t t = s_pmu.getChargeTargetVoltage();
    st->charge_target_mv = t < 6 ? tgt[t] : 0;
    // readRegister() returns -1 on an I2C error: then nothing is read from it (was taken as bits)
    int r18 = s_pmu.readRegister(XPOWERS_AXP2101_CHARGE_GAUGE_WDT_CTRL);
    int r62 = s_pmu.readRegister(XPOWERS_AXP2101_ICC_CHG_SET);
    int r63 = s_pmu.readRegister(XPOWERS_AXP2101_ITERM_CHG_SET_CTRL);
    st->charger_enabled = r18 >= 0 && ((r18 >> 1) & 1);
    r62 = r62 >= 0 ? (r62 & 0x1f) : -1;
    st->charge_ma = r62 < 0 ? 0 : r62 <= 8 ? r62 * 25 : 200 + 100 * (r62 - 8);
    st->end_ma = (r63 >= 0 && (r63 & 0x10)) ? (r63 & 0x0f) * 25 : 0;
    return ESP_OK;
}

// The number on the screen: phones show a steady value from a fuel gauge; ours comes
// from the voltage, which jumps 40-100 mV when a charger is plugged in or out and
// moves with the load. So the shown value is held for 30 s after a USB change and
// then follows the real one by one point per 30 s (per 3 s while it is more than 5
// points away and USB has not changed for 5 min, e.g. after a long sleep). On battery it does not go up, except in the
// first minute after a start (the first samples of a wake-up are not calm yet).
static int display_percent(int real, bool usb)
{
    static int disp = -1;
    static int64_t step_t, hold_until, usb_t;
    static bool last_usb, have;
    int64_t now = esp_timer_get_time();
    if (real < 0) return disp;
    if (have && usb != last_usb) {
        hold_until = now + 30000000;
        usb_t = now;
    }
    last_usb = usb;
    have = true;
    if (disp < 0) {
        disp = real;
        step_t = now;
        return disp;
    }
    if (now < hold_until || real == disp) return disp;
    if (!usb && real > disp && now > 60000000) return disp;
    // fast catch-up only when no USB change in the last 5 min: after a plug / unplug the
    // big difference is the load on the battery, not lost charge
    bool far = real - disp > 5 || disp - real > 5;
    bool fast = far && (!usb_t || now - usb_t > 300000000);
    int64_t gap = fast ? 3000000 : 30000000;
    if (now - step_t >= gap) {
        disp += real > disp ? 1 : -1;
        step_t = now;
    }
    return disp;
}

static power_status_t s_cache;
static int64_t s_cache_t;

static esp_err_t read_cached(power_status_t *st, bool fresh)
{
    if (!s_ok || !s_read_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_read_lock, portMAX_DELAY);
    int64_t now = esp_timer_get_time();
    esp_err_t e = ESP_OK;
    if (fresh || !s_cache_t || now - s_cache_t >= 2000000) {
        power_status_t n = {};
        e = read_now(&n);
        if (e == ESP_OK) {
            n.percent = n.battery_present ? display_percent(n.percent_now, n.usb_present) : -1;
            s_cache = n;
            s_cache_t = now;
        }
    }
    if (e == ESP_OK) *st = s_cache;
    xSemaphoreGive(s_read_lock);
    return e;
}

esp_err_t power_read(power_status_t *st) { return read_cached(st, false); }
esp_err_t power_read_fresh(power_status_t *st) { return read_cached(st, true); }
power_charge_mode_t power_get_charge_mode(void) { return s_mode; }

const char *power_stage_str(power_charge_stage_t s)
{
    switch (s) {
    case POWER_CHG_TRICKLE: return "trickle";
    case POWER_CHG_PRE: return "pre-charge";
    case POWER_CHG_CC: return "constant current";
    case POWER_CHG_CV: return "constant voltage";
    case POWER_CHG_DONE: return "full";
    default: return "not charging";
    }
}

esp_err_t power_set_charge_mode(power_charge_mode_t m)
{
    if (!s_ok) return ESP_ERR_INVALID_STATE;
    s_mode = m;
    bool ok = true;
    if (m == POWER_CHARGE_OFF) {
        s_pmu.disableCellbatteryCharge();  // REG 18H bit 1: battery charger off
    } else {
        ok = s_pmu.setChargeTargetVoltage(m == POWER_CHARGE_LIMIT ? XPOWERS_AXP2101_CHG_VOL_4V
                                                                   : XPOWERS_AXP2101_CHG_VOL_4V2);
        // REG 63: end of charge at 25 mA instead of the default 125 mA. With 125 mA
        // the charger reported "done" at once when the battery was already close to
        // the stop voltage (e.g. 3.96 V with Limit) and then waited for VRECHG
        // (stop - 100 mV, datasheet) - the small watch cell never really filled up.
        // NOT s_pmu.setChargerTerminationCurr(): XPowersLib writes it to REG 62 (the
        // charge CURRENT register) instead of REG 63 - found 2026-11-20, it had left
        // REG 62 = 0x11 (reserved). Write the registers ourselves:
        s_pmu.writeRegister(XPOWERS_AXP2101_ICC_CHG_SET, 0x08);  // REG 62: 200 mA constant charge current (safe for the watch cell)
        int it = s_pmu.readRegister(XPOWERS_AXP2101_ITERM_CHG_SET_CTRL);
        if (it >= 0) s_pmu.writeRegister(XPOWERS_AXP2101_ITERM_CHG_SET_CTRL, (it & 0xE0) | 0x10 | 0x01);  // REG 63: on, 25 mA
        s_pmu.enableCellbatteryCharge();
    }
    int r62 = s_pmu.readRegister(XPOWERS_AXP2101_ICC_CHG_SET), r63 = s_pmu.readRegister(XPOWERS_AXP2101_ITERM_CHG_SET_CTRL);
    ESP_LOGI(TAG, "charge mode %s; REG62 0x%02x (charge %d mA), REG63 0x%02x (end %d mA, %s)",
             m == POWER_CHARGE_OFF ? "off" : m == POWER_CHARGE_LIMIT ? "limit 4.0 V" : "normal 4.2 V", r62,
             (r62 & 0x1f) <= 8 ? (r62 & 0x1f) * 25 : 200 + 100 * ((r62 & 0x1f) - 8), r63, (r63 & 0x0f) * 25,
             (r63 & 0x10) ? "on" : "off");
    return ok ? ESP_OK : ESP_FAIL;
}

