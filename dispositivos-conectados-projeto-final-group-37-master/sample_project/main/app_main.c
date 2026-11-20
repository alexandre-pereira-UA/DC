#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_event.h"
#include "nvs_flash.h"
#include "driver/spi_master.h"

#include "board_pins.h"
#include "system_status.h"
#include "status_led.h"
#include "display.h"
#include "backlight.h"
#include "storage.h"
#include "oplog.h"
#include "sample_hub.h"
#include "sensor_dht20.h"
#include "config.h"
#include "ble.h"
#include "wifi_manager.h"
#include "timesync.h"
#include "telemetry.h"
#include "backlight.h"
#include "esp_event.h"

static const char *TAG = "MAIN_APP";

/* Queue sizes are design decisions justified in the ADRs, not runtime settings */
#define MSG_BUFFER_CAPACITY_SAMPLES  5     /* ADR 0001 */
#define DISPLAY_QUEUE_LEN            2     /* ADR 0003 */
#define STORAGE_QUEUE_LEN            16
#define BLE_QUEUE_LEN                4
#define TELEMETRY_QUEUE_LEN          16    /* removed with RF17 */
#define OPLOG_QUEUE_LEN              16

void app_main(void) {
    ESP_LOGI(TAG, "=== EcoNode Booting ===");

    /* 1. NVS: needed by Wi-Fi, BLE and the persistent sequence number (seq_counter) */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }

    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(ret);

    /* 2. NEW: default event loop, before any module posts or subscribes events
     *    (CONFIG_CHANGED from config, IP_EVENT for timesync, Wi-Fi events) */
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    /* 3. Shared services: status noticeboard and audit log queue */
    ESP_ERROR_CHECK(system_status_init());
    QueueHandle_t oplog_queue = xQueueCreate(OPLOG_QUEUE_LEN, sizeof(oplog_entry_t));
    assert(oplog_queue != NULL);
    ESP_ERROR_CHECK(oplog_init(oplog_queue));

    /* 4. RGB LED: self-test, then the task that mirrors system_status (RF3) */
    ESP_ERROR_CHECK(status_led_init(PIN_STATUS_LED));
    status_led_selftest();
    ESP_ERROR_CHECK(status_led_start_task());

    /* 5. Shared SPI bus (TFT + microSD) and its mutex (ADR 0002) */
    SemaphoreHandle_t spi_mutex = xSemaphoreCreateMutex();
    assert(spi_mutex != NULL);
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = PIN_SPI_MOSI,
        .miso_io_num = PIN_SPI_MISO,
        .sclk_io_num = PIN_SPI_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 160 * 80 * 2 + 8,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

    display_set_spi_mutex(spi_mutex);
    ESP_ERROR_CHECK(display_init());

    /* 6. microSD, then the configuration that lives on it (RF7) */
    bool sd_ok = (storage_mount_sd(PIN_SD_CS, spi_mutex) == ESP_OK);
    if (config_init(sd_ok ? spi_mutex : NULL) != ESP_OK) {
        ESP_LOGE(TAG, "Configuration enforcing failed!");
        system_status_set(SYS_STATUS_CONFIG_ERROR);
    }

    /* 7. NEW: backlight after config (it reads its parameters) and before the boot
     *    screen (otherwise the screen would be dark) (RF6) */
    if (backlight_init(PIN_POTENTIOMETER, PIN_TFT_LIT) == ESP_OK) {
        ESP_ERROR_CHECK(backlight_start_task());
    } else {
        ESP_LOGE(TAG, "Backlight init failed: screen stays at default brightness");
    }

    /* 8. Boot screen with node_id, topic and UUID (RF2) */
    char topic_buf[64] = {0};
    char uuid_buf[40] = {0};
    config_get_telemetry_topic(topic_buf, sizeof(topic_buf));
    config_get_ble_uuid_base(uuid_buf, sizeof(uuid_buf));
    display_show_boot_screen(config_get_node_id(), topic_buf, uuid_buf);
    vTaskDelay(pdMS_TO_TICKS(1800));

    /* 9. Data bus: Message Buffer + dispatcher; consumers subscribe before it starts,
     *    so their queues are still empty when added to QueueSets (display, storage) */
    ESP_ERROR_CHECK(sample_hub_init(MSG_BUFFER_CAPACITY_SAMPLES));

    QueueHandle_t display_queue = sample_hub_subscribe("display", DISPLAY_QUEUE_LEN);
    assert(display_queue != NULL);
    ESP_ERROR_CHECK(display_start(display_queue));

    QueueHandle_t storage_queue = sample_hub_subscribe("storage", STORAGE_QUEUE_LEN);
    assert(storage_queue != NULL);
    ESP_ERROR_CHECK(storage_start_task(storage_queue, oplog_queue, spi_mutex));

    QueueHandle_t ble_queue = sample_hub_subscribe("ble", BLE_QUEUE_LEN);
    assert(ble_queue != NULL);
    if (ble_start(ble_queue) != ESP_OK) {
        ESP_LOGE(TAG, "BLE failed to start: running without BLE");
    }

    QueueHandle_t telemetry_queue = sample_hub_subscribe("telemetry", TELEMETRY_QUEUE_LEN);
    assert(telemetry_queue != NULL);
    if (telemetry_start(telemetry_queue) != ESP_OK) {
        ESP_LOGE(TAG, "Telemetry disabled (missing or invalid URI)");
    }

    ESP_ERROR_CHECK(sample_hub_start());

    /* 10. NEW: register for "got IP" BEFORE Wi-Fi starts, so the first IP event is not
     *     missed and SNTP always starts (RF4') */
    if (timesync_init() != ESP_OK) {
        ESP_LOGE(TAG, "timesync init failed: records stay without UTC");
    }
    if (wifi_manager_init() != ESP_OK || wifi_manager_start() != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi failed to start: running offline");
    }

    /* 11. Producer last: every consumer is ready when the first sample arrives */
    if (dht20_init(PIN_I2C_SDA, PIN_I2C_SCL) == ESP_OK) {
        ESP_ERROR_CHECK(dht20_start_task(sample_hub_get_input()));
    } else {
        ESP_LOGE(TAG, "I2C bus/DHT20 initialization failed!");
        system_status_set(SYS_STATUS_SENSOR_ERROR);
    }

    /* CHANGED: 1000 -> named code */
    oplog_log(OPLOG_LEVEL_INFO, OPLOG_BOOT_COMPLETED, "EcoNode boot sequence completed");
    ESP_LOGI(TAG, "=== EcoNode fully operational ===");
}