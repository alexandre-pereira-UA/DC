#include "ble_battery.h"
#include "power_source.h"
#include "host/ble_hs.h"
#include "esp_log.h"

#define GATT_BAS_SVC_UUID       0x180F
#define GATT_CHR_LEVEL_UUID     0x2A19

static uint16_t s_level_handle = 0;
static uint8_t s_last_level = 0xFF;

// Devolve o nível atual da bateria quando é pedido por BLE.
static int battery_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                             struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_UNLIKELY;
    uint8_t level = power_source_get_level();
    return os_mbuf_append(ctxt->om, &level, sizeof(level)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static const struct ble_gatt_svc_def s_battery_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(GATT_BAS_SVC_UUID),
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = BLE_UUID16_DECLARE(GATT_CHR_LEVEL_UUID),
                .access_cb = battery_access_cb,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_level_handle,
            },
            { 0 }
        },
    },
    { 0 }
};

// Regista o serviço BLE que permite ler a bateria.
void ble_battery_init(void) {
    int rc = ble_gatts_count_cfg(s_battery_svcs);
    if (rc == 0) rc = ble_gatts_add_svcs(s_battery_svcs);
    if (rc != 0) ESP_LOGE("BLE_BAS", "Battery Service registration failed: rc=%d", rc);
}

// Avisa os clientes BLE quando o nível da bateria muda.
void ble_battery_update(void) {
    uint8_t level = power_source_get_level();
    if (level != s_last_level && s_level_handle != 0) {
        s_last_level = level;
        ble_gatts_chr_updated(s_level_handle);   
    }
}
