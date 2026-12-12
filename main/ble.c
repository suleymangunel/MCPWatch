// Bluetooth LE transport for the Claude Desktop Hardware Buddy protocol:
// Nordic UART Service (RX: desktop -> watch writes, TX: watch -> desktop
// notifications), LE Secure Connections bonding with a passkey shown on the
// watch (DisplayOnly), bonds persisted in NVS. The protocol itself is in buddy.c.
#include "ble.h"

#include <stdio.h>
#include <string.h>

#include "buddy.h"
#include "esp_log.h"
#include "esp_random.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "radio_guard.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "ble";
static bool s_on;
static uint8_t s_addr_type;
static char s_name[32] = BLE_NAME_PREFIX;
static volatile uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_tx_handle;

void ble_store_config_init(void);  // NimBLE's NVS bond store (no public header)

// Nordic UART Service, UUIDs little-endian
static const ble_uuid128_t NUS_SVC = BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3,
                                                      0xb5, 0x01, 0x00, 0x40, 0x6e);
static const ble_uuid128_t NUS_RX = BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3,
                                                     0xb5, 0x02, 0x00, 0x40, 0x6e);
static const ble_uuid128_t NUS_TX = BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3,
                                                     0xb5, 0x03, 0x00, 0x40, 0x6e);

static int gap_event(struct ble_gap_event *ev, void *arg);

static int nus_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn;
    (void)attr;
    (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    uint8_t buf[256];
    uint16_t n = 0;
    for (const struct os_mbuf *om = ctxt->om; om; om = SLIST_NEXT(om, om_next)) {
        if (n + om->om_len > sizeof(buf)) {  // larger than the MTU we allow: pass it on in pieces
            buddy_rx(buf, n);
            n = 0;
        }
        uint16_t c = om->om_len < sizeof(buf) ? om->om_len : sizeof(buf);
        memcpy(buf + n, om->om_data, c);
        n += c;
    }
    if (n) buddy_rx(buf, n);
    return 0;
}

static const struct ble_gatt_svc_def SVCS[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &NUS_SVC.u,
        .characteristics =
            (struct ble_gatt_chr_def[]){
                {
                    // writes need an encrypted, authenticated (passkey) link: the first
                    // write from the desktop starts the OS pairing dialog
                    .uuid = &NUS_RX.u,
                    .access_cb = nus_access,
                    .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC |
                             BLE_GATT_CHR_F_WRITE_AUTHEN,
                },
                {
                    // subscribing (CCCD write, always a write *with* response) needs the
                    // encrypted link too: the desktop gets the error and macOS pairs
                    .uuid = &NUS_TX.u,
                    .access_cb = nus_access,
                    .flags = BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC |
                             BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN,
                    .val_handle = &s_tx_handle,
                },
                {0},
            },
    },
    {0},
};

static void advertise(void)
{
    // advertising: flags + the NUS UUID; the name goes in the scan response (31-byte limit)
    struct ble_hs_adv_fields f = {0};
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.uuids128 = (ble_uuid128_t *)&NUS_SVC;
    f.num_uuids128 = 1;
    f.uuids128_is_complete = 1;
    if (ble_gap_adv_set_fields(&f) != 0) {
        ESP_LOGE(TAG, "adv fields");
        return;
    }
    struct ble_hs_adv_fields r = {0};
    r.name = (uint8_t *)s_name;
    r.name_len = strlen(s_name);
    r.name_is_complete = 1;
    if (ble_gap_adv_rsp_set_fields(&r) != 0) {
        ESP_LOGE(TAG, "scan response");
        return;
    }
    struct ble_gap_adv_params p = {0};
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    // slow advertising (default 30-60 ms): leaves the shared radio to Wi-Fi; the
    // desktop still finds the watch within a second or two
    p.itvl_min = BLE_GAP_ADV_ITVL_MS(400);
    p.itvl_max = BLE_GAP_ADV_ITVL_MS(500);
    int rc = ble_gap_adv_start(s_addr_type, NULL, BLE_HS_FOREVER, &p, gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "adv start %d", rc);
    } else {
        ESP_LOGI(TAG, "advertising as %s", s_name);
    }
}

static bool link_encrypted(uint16_t conn)
{
    struct ble_gap_conn_desc d;
    return conn != BLE_HS_CONN_HANDLE_NONE && ble_gap_conn_find(conn, &d) == 0 && d.sec_state.encrypted;
}

// Wi-Fi and Bluetooth share the 2.4 GHz radio. macOS keeps a 15-30 ms connection
// interval, which leaves Wi-Fi too little air time to join a network (association
// and the WPA handshake time out). Once paired, ask for a relaxed interval within
// Apple's rules: interval 60-120 ms, latency 4 (120 ms x 5 = 0.6 s <= 2 s), timeout 5 s.
static void set_interval(uint16_t conn, bool fast)
{
    // fast: 15-30 ms, no latency (a folder push waits for an ack after every 256 bytes);
    // normal: 60-120 ms, latency 4 (leaves the radio to Wi-Fi)
    struct ble_gap_upd_params p = {
        .itvl_min = fast ? 12 : 48,
        .itvl_max = fast ? 24 : 96,
        .latency = fast ? 0 : 4,
        .supervision_timeout = 500,
        .min_ce_len = 0,
        .max_ce_len = 0,
    };
    int rc = ble_gap_update_params(conn, &p);
    if (rc != 0) ESP_LOGW(TAG, "connection update request %d", rc);
}

void ble_set_fast(bool fast)
{
    if (ble_connected()) set_interval(s_conn, fast);
}

static void relax_interval(uint16_t conn)
{
    struct ble_gap_upd_params p = {
        .itvl_min = 48,  // x 1.25 ms = 60 ms
        .itvl_max = 96,  // 120 ms
        .latency = 4,
        .supervision_timeout = 500,  // x 10 ms = 5 s
        .min_ce_len = 0,
        .max_ce_len = 0,
    };
    int rc = ble_gap_update_params(conn, &p);
    if (rc != 0) ESP_LOGW(TAG, "connection update request %d", rc);
}

static int gap_event(struct ble_gap_event *ev, void *arg)
{
    (void)arg;
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status == 0) {
            s_conn = ev->connect.conn_handle;
            ESP_LOGI(TAG, "connected");
            buddy_link(true);
            // ask for security at once: writes without response that hit an encrypted-only
            // characteristic are dropped silently and would never start pairing. A bonded
            // desktop just re-encrypts with the stored key (no code).
            if (!link_encrypted(s_conn)) {  // a bonded desktop may have encrypted already
                int rc = ble_gap_security_initiate(s_conn);
                if (rc != 0 && rc != BLE_HS_EALREADY) ESP_LOGW(TAG, "security initiate %d", rc);
            }
        } else if (s_on) {
            advertise();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnected (%d)", ev->disconnect.reason);
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        buddy_pairing_code(0);
        buddy_link(false);
        if (s_on) advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (s_on && s_conn == BLE_HS_CONN_HANDLE_NONE) advertise();
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG, "encryption %s (%d)", ev->enc_change.status == 0 ? "on" : "failed", ev->enc_change.status);
        buddy_pairing_code(0);  // pairing finished (or failed): hide the code
        if (ev->enc_change.status == 0) relax_interval(ev->enc_change.conn_handle);
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (ev->passkey.params.action == BLE_SM_IOACT_DISP) {
            // DisplayOnly: the watch shows a random 6-digit code, the desktop asks for it
            struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = esp_random() % 1000000};
            ble_sm_inject_io(ev->passkey.conn_handle, &io);
            buddy_pairing_code(io.passkey + 1000000u);  // +1e6: 0 means "hide", a code may be 000000
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        // the desktop forgot us but we still have its bond: drop ours, pair again
        struct ble_gap_conn_desc d;
        if (ble_gap_conn_find(ev->repeat_pairing.conn_handle, &d) == 0) ble_store_util_delete_peer(&d.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_SUBSCRIBE:
        ESP_LOGD(TAG, "subscribe handle %d (TX value %d): notify %d->%d, reason %d", ev->subscribe.attr_handle,
                 s_tx_handle, ev->subscribe.prev_notify, ev->subscribe.cur_notify, ev->subscribe.reason);
        break;
    case BLE_GAP_EVENT_CONN_UPDATE: {
        struct ble_gap_conn_desc d;
        if (ble_gap_conn_find(ev->conn_update.conn_handle, &d) == 0)
            ESP_LOGI(TAG, "connection interval %d.%02d ms, latency %d (%s)", d.conn_itvl * 125 / 100,
                     d.conn_itvl * 125 % 100, d.conn_latency, ev->conn_update.status == 0 ? "ok" : "refused");
        break;
    }
    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "MTU %d", ev->mtu.value);
        break;
    default:
        break;
    }
    return 0;
}

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_addr_type);
    uint8_t a[6] = {0};
    ble_hs_id_copy_addr(s_addr_type, a, NULL);
    snprintf(s_name, sizeof(s_name), "%s-%02X%02X", BLE_NAME_PREFIX, a[1], a[0]);  // a[0] = least significant byte
    ble_svc_gap_device_name_set(s_name);
    advertise();
}

static void on_reset(int reason) { ESP_LOGW(TAG, "host reset %d", reason); }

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
        buddy_start();
        radio_guard_take();  // the controller switches the radio on: not while the token is being made
        esp_err_t ie = nimble_port_init();
        radio_guard_give();
        if (ie != ESP_OK) {
            ESP_LOGE(TAG, "nimble init failed");
            return;
        }
        ble_hs_cfg.sync_cb = on_sync;
        ble_hs_cfg.reset_cb = on_reset;
        ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
        // LE Secure Connections, bonding, MITM protection by a passkey the watch displays
        ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
        ble_hs_cfg.sm_bonding = 1;
        ble_hs_cfg.sm_mitm = 1;
        ble_hs_cfg.sm_sc = 1;
        ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
        ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
        ble_svc_gap_init();
        ble_svc_gatt_init();
        if (ble_gatts_count_cfg(SVCS) != 0 || ble_gatts_add_svcs(SVCS) != 0) ESP_LOGE(TAG, "GATT services");
        ble_store_config_init();
        s_on = true;
        nimble_port_freertos_init(host_task);
    } else {
        s_on = false;
        ble_gap_adv_stop();
        if (s_conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);
        radio_guard_take();
        if (nimble_port_stop() == 0) {
            nimble_port_deinit();
        }
        radio_guard_give();
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        buddy_link(false);
        ESP_LOGI(TAG, "off");
    }
}

bool ble_is_enabled(void) { return s_on; }
const char *ble_name(void) { return s_name; }
bool ble_connected(void) { return s_on && s_conn != BLE_HS_CONN_HANDLE_NONE; }
bool ble_encrypted(void) { return ble_connected() && link_encrypted(s_conn); }

bool ble_peer_id(uint8_t out[6])
{
    struct ble_gap_conn_desc d;
    uint16_t conn = s_conn;
    if (conn == BLE_HS_CONN_HANDLE_NONE || ble_gap_conn_find(conn, &d) != 0) return false;
    memcpy(out, d.peer_id_addr.val, 6);  // the identity address: the same computer after a bond, not a random one
    return true;
}

bool ble_send_line(const char *json)
{
    uint16_t conn = s_conn;
    if (!s_on || !link_encrypted(conn)) return false;  // nothing goes out over an open link
    size_t len = strlen(json);
    // macOS reports a larger MTU but drops notifications over ~182 bytes (the
    // reference firmware caps at 180 too): longer lines go out in pieces
    int chunk = ble_att_mtu(conn) - 3;
    if (chunk > 180) chunk = 180;
    if (chunk < 20) chunk = 20;
    for (size_t off = 0; off <= len;) {
        size_t n = len + 1 - off;  // +1: the '\n'
        if (n > (size_t)chunk) n = chunk;
        struct os_mbuf *om = ble_hs_mbuf_from_flat(json + off, off + n > len ? n - 1 : n);
        if (!om) return false;
        if (off + n > len && os_mbuf_append(om, "\n", 1) != 0) {
            os_mbuf_free_chain(om);
            return false;
        }
        int rc = BLE_HS_ENOMEM;
        for (int tries = 0; tries < 20; tries++) {  // notification buffers busy: wait a little
            rc = ble_gatts_notify_custom(conn, s_tx_handle, om);
            if (rc != BLE_HS_ENOMEM) break;
            vTaskDelay(pdMS_TO_TICKS(10));
            om = ble_hs_mbuf_from_flat(json + off, off + n > len ? n - 1 : n);
            if (!om) return false;
            if (off + n > len) os_mbuf_append(om, "\n", 1);
        }
        if (rc != 0) {
            ESP_LOGW(TAG, "notify %d", rc);
            return false;
        }
        off += n;
        if (off <= len) vTaskDelay(pdMS_TO_TICKS(4));  // let the stack flush before the next piece
    }
    return true;
}

void ble_forget_bonds(void)
{
    if (s_on) ble_store_clear();
}
