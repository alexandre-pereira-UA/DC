#include "ble.h"
#include "ble_ess.h"
#include "config.h"
#include "system_status.h"
#include "esp_log.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "BLE_GAP";

static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint8_t s_own_addr_type;

static void start_advertising(void);

static int gap_event_cb(struct ble_gap_event *event, void *arg) {
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                s_conn_handle = event->connect.conn_handle;
                ESP_LOGI(TAG, "BLE Connected (handle: %d)", s_conn_handle);
                system_status_clear(SYS_STATUS_BLE_ADV);
                system_status_set(SYS_STATUS_BLE_CONN); // Atualiza barra do TFT!
            } else {
                start_advertising();
            }
            break;

        case BLE_GAP_EVENT_DISCONNECT:
            ESP_LOGI(TAG, "BLE Disconnected. Resuming advertising...");
            s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
            system_status_clear(SYS_STATUS_BLE_CONN);
            system_status_set(SYS_STATUS_BLE_ADV); // Atualiza barra do TFT!
            start_advertising();
            break;

        case BLE_GAP_EVENT_ADV_COMPLETE:
            start_advertising();
            break;

        case BLE_GAP_EVENT_SUBSCRIBE:
            ESP_LOGI(TAG, "Subscribe event: cur_notify=%d for attr=%d",
                     event->subscribe.cur_notify, event->subscribe.attr_handle);
            break;
    }
    return 0;
}

static void start_advertising(void) {
    struct ble_gap_adv_params adv_params;
    struct ble_hs_adv_fields fields;
    int rc;

    memset(&fields, 0, sizeof(fields));

    // Flags: BLE Geralmente Descobrível
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;

    // Inclui UUID do ESS (0x181A) no anúncio
    fields.uuids16 = (ble_uuid16_t[]){ BLE_UUID16_INIT(0x181A) };
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;

    // Nome dinâmico: EcoNode-<node_id>
    char dev_name[32];
    snprintf(dev_name, sizeof(dev_name), "EcoNode-%u", config_get_node_id());
    fields.name = (uint8_t *)dev_name;
    fields.name_len = strlen(dev_name);
    fields.name_is_complete = 1;

    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "Failed to set advertising fields; rc=%d", rc);
        return;
    }

    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND; // Conectável
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN; // Descobrível

    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &adv_params, gap_event_cb, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "Failed to start advertising; rc=%d", rc);
    } else {
        ESP_LOGI(TAG, "BLE Advertising started as '%s'", dev_name);
        system_status_set(SYS_STATUS_BLE_ADV);
    }
}

static void on_sync(void) {
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_own_addr_type);
    start_advertising();
}

static void nimble_host_task(void *param) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void ble_gap_init_stack(void) {
    nimble_port_init();

    // Configurações NimBLE
    ble_hs_cfg.sync_cb = on_sync;

    // Inicializa serviços GAP e GATT padrão
    ble_svc_gap_init();
    ble_svc_gatt_init();

    // Inicializa o serviço ESS
    ble_ess_init();

    // Define nome do nó no GAP
    char dev_name[32];
    snprintf(dev_name, sizeof(dev_name), "EcoNode-%u", config_get_node_id());
    ble_svc_gap_device_name_set(dev_name);

    nimble_port_freertos_init(nimble_host_task);
}

uint16_t ble_gap_get_conn_handle(void) {
    return s_conn_handle;
}