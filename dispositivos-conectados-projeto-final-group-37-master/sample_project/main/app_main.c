#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_pm.h"
#include "nvs_flash.h"
#include "driver/spi_master.h"
#include <stdio.h>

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
#include "power_source.h"   /* RF19 */
#include "power_mgmt.h"     /* RF11 */

static const char *TAG = "MAIN_APP";

#define MSG_BUFFER_CAPACITY_SAMPLES  5     /* sensor -> dispatcher */
#define DISPLAY_QUEUE_LEN            2
#define STORAGE_QUEUE_LEN            16
#define BLE_QUEUE_LEN                4
#define OPLOG_QUEUE_LEN              16

#if CONFIG_PM_PROFILING
/* Diagnóstico RF11: a cada 30 s mostra o tempo em cada modo (SLEEP, APB_MIN, ...) e que locks
 * estão ativos. Desligar CONFIG_PM_PROFILING antes da medição final do RNF8. */
static void pm_dump_task(void *arg) {
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(30000));
        esp_pm_dump_locks(stdout);
    }
}
#endif

/* RF11: no light sleep o ESP-IDF isola os GPIO (saídas e pull-ups desligados). Estes pinos têm de
 * manter o nível: sem isto o RST/CS do TFT e o CS do SD ficam a flutuar e o ecrã pode fazer reset
 * (ecrã preto) ou o cartão ver comandos falsos. */
static void keep_pins_in_sleep(void) {
    const gpio_num_t pins[] = {
        PIN_TFT_RST, PIN_TFT_CS, PIN_TFT_DC,      /* ecrã */
        PIN_SD_CS,                                /* cartão SD */
        PIN_SPI_CLK, PIN_SPI_MOSI,                /* barramento SPI parado no nível de repouso */
        PIN_STATUS_LED,                           /* LED WS2812: linha de dados sem ruído */
        PIN_PPK_MARKER,                           /* RF16: marcador do D0 da PPK2 */
    };
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
        gpio_sleep_sel_dis(pins[i]);
    }
}

void app_main(void) {
    ESP_LOGI(TAG, "=== EcoNode Booting ===");

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_event_loop_create_default());

    ESP_ERROR_CHECK(system_status_init());
    QueueHandle_t oplog_queue = xQueueCreate(OPLOG_QUEUE_LEN, sizeof(oplog_entry_t));
    assert(oplog_queue != NULL);
    ESP_ERROR_CHECK(oplog_init(oplog_queue));

    ESP_ERROR_CHECK(status_led_init(PIN_STATUS_LED));
    status_led_selftest();
    ESP_ERROR_CHECK(status_led_start_task());

    /* Barramento SPI partilhado pelo TFT e pelo cartão SD (ADR 0002) */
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

    bool sd_ok = (storage_mount_sd(PIN_SD_CS, spi_mutex) == ESP_OK);
    if (config_init(sd_ok ? spi_mutex : NULL) != ESP_OK) {
        ESP_LOGE(TAG, "Configuration enforcing failed!");
        system_status_set(SYS_STATUS_CONFIG_ERROR);
    }

    /* RF19: depois do config_init, porque lê o bloco "power" do config */
    if (power_source_init() != ESP_OK) {
        ESP_LOGE(TAG, "Power source init failed: battery reported as 100%%");
    }

    if (backlight_init(PIN_POTENTIOMETER, PIN_TFT_LIT, PIN_BUTTON_BOOT) == ESP_OK) {
        ESP_ERROR_CHECK(backlight_start_task());
    } else {
        ESP_LOGE(TAG, "Backlight init failed: screen stays at default brightness");
    }

    char topic_buf[64] = {0};
    char uuid_buf[40] = {0};
    config_get_telemetry_topic(topic_buf, sizeof(topic_buf));
    config_get_ble_uuid_base(uuid_buf, sizeof(uuid_buf));
    display_show_boot_screen(config_get_node_id(), topic_buf, uuid_buf);
    vTaskDelay(pdMS_TO_TICKS(1800));

    ESP_ERROR_CHECK(sample_hub_init(MSG_BUFFER_CAPACITY_SAMPLES));

    QueueHandle_t live_queue = sample_hub_subscribe("live", 2);   /* RF14: observadores CoAP */
    assert(live_queue != NULL);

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

    if (telemetry_start(live_queue) != ESP_OK) {
        ESP_LOGE(TAG, "Telemetry failed to start: running without telemetry");
    }

    ESP_ERROR_CHECK(sample_hub_start());

    if (timesync_init() != ESP_OK) {
        ESP_LOGE(TAG, "timesync init failed: records stay without UTC");
    }
    if (wifi_manager_init() != ESP_OK || wifi_manager_start() != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi failed to start: running offline");
    }

    if (dht20_init(PIN_I2C_SDA, PIN_I2C_SCL) == ESP_OK) {
        ESP_ERROR_CHECK(dht20_start_task(sample_hub_get_input()));
    } else {
        ESP_LOGE(TAG, "I2C bus/DHT20 initialization failed!");
        system_status_set(SYS_STATUS_SENSOR_ERROR);
    }

    /* RF11: light sleep só depois de todos os pinos estarem configurados e fixos para o sono */
    keep_pins_in_sleep();
    if (power_mgmt_init() != ESP_OK) {
        ESP_LOGE(TAG, "Power management not active");
    }
#if CONFIG_PM_PROFILING
    xTaskCreate(pm_dump_task, "pm_dump", 3072, NULL, 1, NULL);
#endif

    oplog_log(OPLOG_LEVEL_INFO, OPLOG_BOOT_COMPLETED, "EcoNode boot sequence completed");
    ESP_LOGI(TAG, "=== EcoNode fully operational ===");
}