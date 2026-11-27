#include "ble_gap.h"
#include "ble_ess.h"
#include "ble_config.h"
#include "config.h"
#include "system_status.h"
#include "oplog.h"
#include "esp_log.h"
#include "esp_random.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "BLE_GAP";

/* NimBLE provides this function without a public header (same as the ESP-IDF examples) */
void ble_store_config_init(void);

static bool s_temp_subscribed = false;
static bool s_hum_subscribed = false;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint8_t s_own_addr_type;

bool ble_gap_is_temp_subscribed(void) { return s_temp_subscribed; }
bool ble_gap_is_hum_subscribed(void)  { return s_hum_subscribed; }
uint16_t ble_gap_get_conn_handle(void) { return s_conn_handle; }

static void start_advertising(void);

static void log_security_state(uint16_t conn_handle) {
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(conn_handle, &desc) == 0) {
        ESP_LOGI(TAG, "Link security: encrypted=%d authenticated=%d bonded=%d key_size=%d",
                 desc.sec_state.encrypted, desc.sec_state.authenticated,
                 desc.sec_state.bonded, desc.sec_state.key_size);
    }
}

static int gap_event_cb(struct ble_gap_event *event, void *arg) {
    (void)arg;
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                s_conn_handle = event->connect.conn_handle;
                ESP_LOGI(TAG, "BLE connected (handle %d)", s_conn_handle);
                system_status_clear(SYS_STATUS_BLE_ADV);
                system_status_set(SYS_STATUS_BLE_CONN);
            } else {
                start_advertising();
            }
            break;

        case BLE_GAP_EVENT_DISCONNECT:
            ESP_LOGI(TAG, "BLE disconnected (reason 0x%x): advertising again", event->disconnect.reason);
            s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
            s_temp_subscribed = false;
            s_hum_subscribed = false;
            system_status_clear(SYS_STATUS_BLE_CONN);
            start_advertising();
            break;

        case BLE_GAP_EVENT_ADV_COMPLETE:
            start_advertising();
            break;

        case BLE_GAP_EVENT_SUBSCRIBE:
            if (event->subscribe.attr_handle == ble_ess_get_temp_handle()) {
                s_temp_subscribed = event->subscribe.cur_notify;
            } else if (event->subscribe.attr_handle == ble_ess_get_hum_handle()) {
                s_hum_subscribed = event->subscribe.cur_notify;
            }
            break;

        /* ---- Security Manager (lab 6, question 10, from the NimBLE_Security example) ---- */

        case BLE_GAP_EVENT_PASSKEY_ACTION:
            if (event->passkey.params.action == BLE_SM_IOACT_DISP) {
                struct ble_sm_io pkey = {0};
                pkey.action = BLE_SM_IOACT_DISP;
                pkey.passkey = esp_random() % 1000000;          /* 6-digit code */
                /* Console only this week; shown on the TFT with RF9' (v2.0) */
                ESP_LOGI(TAG, "Pairing passkey: %06lu", (unsigned long)pkey.passkey);
                int rc = ble_sm_inject_io(event->passkey.conn_handle, &pkey);
                if (rc != 0) ESP_LOGE(TAG, "ble_sm_inject_io failed: rc=%d", rc);
            }
            break;

        case BLE_GAP_EVENT_ENC_CHANGE:
            ESP_LOGI(TAG, "Encryption change: status=%d", event->enc_change.status);
            log_security_state(event->enc_change.conn_handle);
            if (event->enc_change.status == 0) {
                oplog_log(OPLOG_LEVEL_INFO, OPLOG_BLE_PAIRED, "BLE link encrypted");
            }
            break;

        case BLE_GAP_EVENT_REPEAT_PAIRING: {
            /* The phone lost its keys: forget the old bond and pair again */
            struct ble_gap_conn_desc desc;
            if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
                ble_store_util_delete_peer(&desc.peer_id_addr);
            }
            return BLE_GAP_REPEAT_PAIRING_RETRY;
        }

        default:
            break;
    }
    return 0;
}

static void start_advertising(void) {
    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids16 = (ble_uuid16_t[]){ BLE_UUID16_INIT(0x181A) };
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;

    char dev_name[32];
    snprintf(dev_name, sizeof(dev_name), "EcoNode-%u", config_get_node_id());
    fields.name = (uint8_t *)dev_name;
    fields.name_len = strlen(dev_name);
    fields.name_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&fields);              /* 21 of 31 bytes */
    if (rc != 0) {
        ESP_LOGE(TAG, "Failed to set advertising fields; rc=%d", rc);
        return;
    }

    /* The 128-bit configuration service UUID (18 bytes) does not fit: scan response */
    const ble_uuid128_t *cfg_uuid = ble_config_get_service_uuid();
    if (cfg_uuid != NULL) {
        struct ble_hs_adv_fields rsp;
        memset(&rsp, 0, sizeof(rsp));
        rsp.uuids128 = cfg_uuid;
        rsp.num_uuids128 = 1;
        rsp.uuids128_is_complete = 1;
        rc = ble_gap_adv_rsp_set_fields(&rsp);
        if (rc != 0) ESP_LOGW(TAG, "Failed to set scan response; rc=%d", rc);
    }

    struct ble_gap_adv_params adv_params;
    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &adv_params, gap_event_cb, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "Failed to start advertising; rc=%d", rc);
    } else {
        ESP_LOGI(TAG, "Advertising as '%s'", dev_name);
        system_status_set(SYS_STATUS_BLE_ADV);
    }
}

static void on_sync(void) {
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "BLE address setup failed; rc=%d", rc);
        return;
    }
    start_advertising();
}

static void nimble_host_task(void *param) {
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void ble_gap_init_stack(void) {
    nimble_port_init();

    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;

    /* Passkey Entry: the node only has a display; bonding and MITM protection (lab 6, Q10) */
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;                                   /* LE Secure Connections when the phone supports it */
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_ess_init();
    if (ble_config_init() != ESP_OK) {
        ESP_LOGE(TAG, "Configuration service not available (RF9/RF10)");
    }

    char dev_name[32];
    snprintf(dev_name, sizeof(dev_name), "EcoNode-%u", config_get_node_id());
    ble_svc_gap_device_name_set(dev_name);

    ble_store_config_init();                                 /* bonds kept in RAM (NVS: RF9', v2.0) */
    nimble_port_freertos_init(nimble_host_task);
}