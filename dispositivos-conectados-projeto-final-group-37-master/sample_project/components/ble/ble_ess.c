#include "ble_ess.h"
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include <math.h>


#define GATT_ESS_SVC_UUID       0x181A
#define GATT_CHR_TEMP_UUID      0x2A6E
#define GATT_CHR_HUM_UUID       0x2A6F

#define ESS_TEMP_UNKNOWN        ((int16_t)0x8000)
#define ESS_HUM_UNKNOWN         ((uint16_t)0xFFFF)

static int16_t s_cached_temp = ESS_TEMP_UNKNOWN;
static uint16_t s_cached_hum = ESS_HUM_UNKNOWN;
static SemaphoreHandle_t s_ess_mutex = NULL;

static uint16_t s_temp_val_handle = 0;
static uint16_t s_hum_val_handle = 0;

// Devolve a temperatura ou a humidade pedida por BLE.
static int ess_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                         struct ble_gatt_access_ctxt *ctxt, void *arg) {
    uint16_t uuid16 = ble_uuid_u16(ctxt->chr->uuid);

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        if (uuid16 == GATT_CHR_TEMP_UUID) {
            int16_t temp_to_send;
            xSemaphoreTake(s_ess_mutex, portMAX_DELAY);
            temp_to_send = s_cached_temp;
            xSemaphoreGive(s_ess_mutex);

            int rc = os_mbuf_append(ctxt->om, &temp_to_send, sizeof(temp_to_send));
            return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        } else if (uuid16 == GATT_CHR_HUM_UUID) {
            uint16_t hum_to_send;
            xSemaphoreTake(s_ess_mutex, portMAX_DELAY);
            hum_to_send = s_cached_hum;
            xSemaphoreGive(s_ess_mutex);

            int rc = os_mbuf_append(ctxt->om, &hum_to_send, sizeof(hum_to_send));
            return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
    }
    return BLE_ATT_ERR_UNLIKELY;
}

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(GATT_ESS_SVC_UUID),
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = BLE_UUID16_DECLARE(GATT_CHR_TEMP_UUID),
                .access_cb = ess_access_cb,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_temp_val_handle,
            },
            {
                .uuid = BLE_UUID16_DECLARE(GATT_CHR_HUM_UUID),
                .access_cb = ess_access_cb,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_hum_val_handle,
            },
            { 0 } 
        },
    },
    { 0 } 
};

// Cria o serviço BLE para ler temperatura e humidade.
void ble_ess_init(void) {
    if (!s_ess_mutex) {
        s_ess_mutex = xSemaphoreCreateMutex();
    }
    ble_gatts_count_cfg(s_gatt_svcs);
    ble_gatts_add_svcs(s_gatt_svcs);
}

// Atualiza os valores guardados para temperatura e humidade.
void ble_ess_update_values(bool valid, float temp, float hum) {
    xSemaphoreTake(s_ess_mutex, portMAX_DELAY);
    if (!valid) {
        s_cached_temp = ESS_TEMP_UNKNOWN;
        s_cached_hum = ESS_HUM_UNKNOWN;
    } else {
        int32_t t = (int32_t)lroundf(temp * 100.0f);
        if (t < -27315) t = -27315;
        if (t > 32767)  t = 32767;
        s_cached_temp = (int16_t)t;

        int32_t h = (int32_t)lroundf(hum * 100.0f);
        if (h < 0)     h = 0;
        if (h > 10000) h = 10000;
        s_cached_hum = (uint16_t)h;
    }
    xSemaphoreGive(s_ess_mutex);
}

// Devolve o identificador BLE do valor da temperatura.
uint16_t ble_ess_get_temp_handle(void) { return s_temp_val_handle; }

// Devolve o identificador BLE do valor da humidade.
uint16_t ble_ess_get_hum_handle(void)  { return s_hum_val_handle; }