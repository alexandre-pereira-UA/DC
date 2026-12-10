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
#include "power_source.h"   
#include "power_mgmt.h"     

static const char *TAG = "MAIN_APP";

#define MSG_BUFFER_CAPACITY_SAMPLES  5     
#define DISPLAY_QUEUE_LEN            2
#define STORAGE_QUEUE_LEN            16
#define BLE_QUEUE_LEN                4
#define OPLOG_QUEUE_LEN              16

#if CONFIG_PM_PROFILING
// Mostra periodicamente os bloqueios de gestão de energia.
static void pm_dump_task(void *arg) {
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(30000));
        esp_pm_dump_locks(stdout);
    }
}
#endif

// Mantém os pinos definidos para não mudarem durante o modo de suspensão.
static void keep_pins_in_sleep(void) {
    const gpio_num_t pins[] = {
        PIN_TFT_RST, PIN_TFT_CS, PIN_TFT_DC,      
        PIN_SD_CS,                                
        PIN_SPI_CLK, PIN_SPI_MOSI,                
        PIN_STATUS_LED,                           
        PIN_PPK_MARKER,                           
    };
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
        gpio_sleep_sel_dis(pins[i]);
    }
}

// Inicia os componentes e as tarefas do dispositivo.
void app_main(void) {
    ESP_LOGI(TAG, "=== EcoNode Booting ===");

    esp_err_t ret = nvs_flash_init();
    // Recria a NVS se estiver sem espaço ou numa versão antiga.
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
    // Assinala erro se não for possível carregar as definições.
    if (config_init(sd_ok ? spi_mutex : NULL) != ESP_OK) {
        ESP_LOGE(TAG, "Configuration enforcing failed!");
        system_status_set(SYS_STATUS_CONFIG_ERROR);
    }

    // Regista a falha se não for possível iniciar a fonte de energia.
    if (power_source_init() != ESP_OK) {
        ESP_LOGE(TAG, "Power source init failed: battery reported as 100%%");
    }

    // Inicia o controlo do brilho apenas se a sua configuração resultar.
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

    QueueHandle_t live_queue = sample_hub_subscribe("live", 2);   
    assert(live_queue != NULL);

    QueueHandle_t display_queue = sample_hub_subscribe("display", DISPLAY_QUEUE_LEN);
    assert(display_queue != NULL);
    ESP_ERROR_CHECK(display_start(display_queue));

    QueueHandle_t storage_queue = sample_hub_subscribe("storage", STORAGE_QUEUE_LEN);
    assert(storage_queue != NULL);
    ESP_ERROR_CHECK(storage_start_task(storage_queue, oplog_queue, spi_mutex));

    QueueHandle_t ble_queue = sample_hub_subscribe("ble", BLE_QUEUE_LEN);
    assert(ble_queue != NULL);
    // Continua sem BLE se o serviço não iniciar.
    if (ble_start(ble_queue) != ESP_OK) {
        ESP_LOGE(TAG, "BLE failed to start: running without BLE");
    }

    // Continua sem telemetria se o serviço não iniciar.
    if (telemetry_start(live_queue) != ESP_OK) {
        ESP_LOGE(TAG, "Telemetry failed to start: running without telemetry");
    }

    ESP_ERROR_CHECK(sample_hub_start());

    // Regista a falha se não for possível preparar a sincronização da hora.
    if (timesync_init() != ESP_OK) {
        ESP_LOGE(TAG, "timesync init failed: records stay without UTC");
    }
    // Avisa se o Wi-Fi não conseguir iniciar.
    if (wifi_manager_init() != ESP_OK || wifi_manager_start() != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi failed to start: running offline");
    }

    // Inicia as medições apenas se o sensor estiver pronto.
    if (dht20_init(PIN_I2C_SDA, PIN_I2C_SCL) == ESP_OK) {
        ESP_ERROR_CHECK(dht20_start_task(sample_hub_get_input()));
    } else {
        ESP_LOGE(TAG, "I2C bus/DHT20 initialization failed!");
        system_status_set(SYS_STATUS_SENSOR_ERROR);
    }

    keep_pins_in_sleep();
    // Regista a falha se a gestão de energia não iniciar.
    if (power_mgmt_init() != ESP_OK) {
        ESP_LOGE(TAG, "Power management not active");
    }
#if CONFIG_PM_PROFILING
    xTaskCreate(pm_dump_task, "pm_dump", 3072, NULL, 1, NULL);
#endif

    oplog_log(OPLOG_LEVEL_INFO, OPLOG_BOOT_COMPLETED, "EcoNode boot sequence completed");
    ESP_LOGI(TAG, "=== EcoNode fully operational ===");
}