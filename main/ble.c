#include "ble.h"

#include "esp_log.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"

static const char *TAG = "ble";
static bool s_on;
static uint8_t s_addr_type;

static int gap_event(struct ble_gap_event *ev, void *arg);

static void advertise(void)
{
    struct ble_hs_adv_fields f = {0};
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.name = (uint8_t *)BLE_DEVICE_NAME;
    f.name_len = sizeof(BLE_DEVICE_NAME) - 1;
    f.name_is_complete = 1;
    if (ble_gap_adv_set_fields(&f) != 0) {
        ESP_LOGE(TAG, "adv fields");
        return;
    }
    struct ble_gap_adv_params p = {0};
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    int rc = ble_gap_adv_start(s_addr_type, NULL, BLE_HS_FOREVER, &p, gap_event, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv start %d", rc);
    } else {
        ESP_LOGI(TAG, "advertising as %s", BLE_DEVICE_NAME);
    }
}

static int gap_event(struct ble_gap_event *ev, void *arg)
{
    (void)arg;
    if (ev->type == BLE_GAP_EVENT_DISCONNECT || ev->type == BLE_GAP_EVENT_ADV_COMPLETE) {
        if (s_on) {
            advertise();
        }
    }
    return 0;
}

static void on_sync(void)
{
    ble_hs_id_infer_auto(0, &s_addr_type);
    advertise();
}

static void host_task(void *param)
{
    (void)param;
    nimble_port_run();  // returns after nimble_port_stop()
    nimble_port_freertos_deinit();
}

void ble_set_enabled(bool on)
{
    if (on == s_on) {
        return;
    }
    if (on) {
        if (nimble_port_init() != ESP_OK) {
            ESP_LOGE(TAG, "nimble init failed");
            return;
        }
        ble_hs_cfg.sync_cb = on_sync;
        ble_svc_gap_init();
        ble_svc_gap_device_name_set(BLE_DEVICE_NAME);
        s_on = true;
        nimble_port_freertos_init(host_task);
    } else {
        s_on = false;
        ble_gap_adv_stop();
        if (nimble_port_stop() == 0) {
            nimble_port_deinit();
        }
        ESP_LOGI(TAG, "off");
    }
}

bool ble_is_enabled(void)
{
    return s_on;
}
