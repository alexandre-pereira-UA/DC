#include "ble.h"
#include "ble_ess.h"
#include "sample_data.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"

static const char *TAG = "BLE_TASK";

extern void ble_gap_init_stack(void);
extern uint16_t ble_gap_get_conn_handle(void);
extern bool ble_gap_is_temp_subscribed(void);
extern bool ble_gap_is_hum_subscribed(void);

static void ble_consumer_task(void *arg) {
    QueueHandle_t q = (QueueHandle_t)arg;
    sensor_sample_t sample;

    for (;;) {
        if (xQueueReceive(q, &sample, portMAX_DELAY) == pdTRUE) {
            bool valid = (sample.flags & SAMPLE_FLAG_VALID) != 0;

            ble_ess_update_values(valid, sample.temperature, sample.humidity);

            uint16_t conn_hdl = ble_gap_get_conn_handle();
            if (conn_hdl != BLE_HS_CONN_HANDLE_NONE) {
                bool notified = false;
                if (ble_gap_is_temp_subscribed()) {
                    ble_gatts_chr_updated(ble_ess_get_temp_handle());
                    notified = true;
                }
                if (ble_gap_is_hum_subscribed()) {
                    ble_gatts_chr_updated(ble_ess_get_hum_handle());
                    notified = true;
                }
                if (notified) {
                    ESP_LOGI(TAG, "Sent ESS notifications to client %d (Valid: %d)", conn_hdl, valid);
                }
            }
        }
    }
}

esp_err_t ble_start(QueueHandle_t sample_queue) {
    if (sample_queue == NULL) return ESP_ERR_INVALID_ARG;

    ble_gap_init_stack();

    BaseType_t res = xTaskCreate(ble_consumer_task, "ble_task", 4096, sample_queue, 3, NULL);
    return (res == pdPASS) ? ESP_OK : ESP_FAIL;
}