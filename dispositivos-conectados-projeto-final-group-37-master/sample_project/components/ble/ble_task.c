#include "ble.h"
#include "ble_gap.h"
#include "ble_ess.h"
#include "ble_config.h"
#include "sample_data.h"
#include "system_status.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "host/ble_hs.h"

static const char *TAG = "BLE_TASK";

static QueueHandle_t s_sample_queue = NULL;
static SemaphoreHandle_t s_status_changed = NULL;   /* given by system_status (ADR 0006) */
static QueueHandle_t s_cmd_queue = NULL;            /* commands from GATT writes (ble_config) */

static void handle_sample(const sensor_sample_t *sample) {
    bool valid = (sample->flags & SAMPLE_FLAG_VALID) != 0;
    ble_ess_update_values(valid, sample->temperature, sample->humidity);

    if (ble_gap_get_conn_handle() == BLE_HS_CONN_HANDLE_NONE) return;
    if (ble_gap_is_temp_subscribed()) ble_gatts_chr_updated(ble_ess_get_temp_handle());
    if (ble_gap_is_hum_subscribed())  ble_gatts_chr_updated(ble_ess_get_hum_handle());
}

/* Waits on a QueueSet: samples, status changes and configuration commands (RNF1) */
static void ble_consumer_task(void *arg) {
    QueueSetHandle_t input_set = (QueueSetHandle_t)arg;
    for (;;) {
        QueueSetMemberHandle_t ready = xQueueSelectFromSet(input_set, portMAX_DELAY);
        if (ready == s_sample_queue) {
            sensor_sample_t sample;
            if (xQueueReceive(s_sample_queue, &sample, 0) == pdTRUE) handle_sample(&sample);
        } else if (ready == s_status_changed) {
            xSemaphoreTake(s_status_changed, 0);
            ble_config_notify_status();                  /* provisioning state may have changed */
        } else if (s_cmd_queue != NULL && ready == s_cmd_queue) {
            ble_config_process_next_cmd();               /* SD write happens here, not in the host task */
        }
    }
}

esp_err_t ble_start(QueueHandle_t sample_queue) {
    if (sample_queue == NULL) return ESP_ERR_INVALID_ARG;
    s_sample_queue = sample_queue;

    ble_gap_init_stack();                                /* registers ESS + config service */
    s_cmd_queue = ble_config_get_cmd_queue();            /* NULL if the config service is disabled */

    s_status_changed = xSemaphoreCreateBinary();
    if (s_status_changed == NULL) return ESP_ERR_NO_MEM;

    /* Members must be empty when added: called before sample_hub_start() */
    UBaseType_t set_len = uxQueueSpacesAvailable(sample_queue) + 1;
    if (s_cmd_queue) set_len += uxQueueSpacesAvailable(s_cmd_queue);
    QueueSetHandle_t input_set = xQueueCreateSet(set_len);
    if (input_set == NULL) return ESP_ERR_NO_MEM;
    if (xQueueAddToSet(sample_queue, input_set) != pdPASS ||
        xQueueAddToSet(s_status_changed, input_set) != pdPASS ||
        (s_cmd_queue && xQueueAddToSet(s_cmd_queue, input_set) != pdPASS)) {
        return ESP_FAIL;
    }
    esp_err_t err = system_status_add_listener_semaphore(s_status_changed);
    if (err != ESP_OK) return err;

    if (xTaskCreate(ble_consumer_task, "ble_task", 4096, input_set, 3, NULL) != pdPASS) return ESP_FAIL;
    ESP_LOGI(TAG, "BLE consumer task started");
    return ESP_OK;
}