#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "driver/spi_master.h"

#include "board_pins.h"
#include "system_status.h"
#include "status_led.h"
#include "display.h"
#include "storage.h"
#include "oplog.h"
#include "sample_hub.h"
#include "sensor_dht20.h"
#include "config.h"
#include "ble.h"
#include "wifi_manager.h"

static const char *TAG = "MAIN_APP";

#define MSG_BUFFER_CAPACITY_SAMPLES  5
#define DISPLAY_QUEUE_LEN            2
#define STORAGE_QUEUE_LEN            16
#define BLE_QUEUE_LEN                4
#define OPLOG_QUEUE_LEN              16

void app_main(void) {
    ESP_LOGI(TAG, "=== EcoNode Booting ===");

    // 0. Inicializar NVS Flash (Obrigatório para Bluetooth e Wi-Fi)
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // 1. Estado Partilhado do Sistema (Event Group - Layer 5)
    ESP_ERROR_CHECK(system_status_init());

    // 2. LED RGB de Estado (RF3) - Auto-teste das 4 cores e início da tarefa
    ESP_ERROR_CHECK(status_led_init(PIN_STATUS_LED));
    status_led_selftest();
    ESP_ERROR_CHECK(status_led_start_task());

    // 3. Barramento SPI2_HOST partilhado + Mutex de arbitragem (ADR 0002)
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

    // 4. Inicializar Ecrã TFT ST7735 (RF2 / RF6)
    display_set_spi_mutex(spi_mutex);
    ESP_ERROR_CHECK(display_init());

    // 5. Montar Cartão microSD e carregar Configuração JSON (RF4 / RF7)
    bool sd_ok = (storage_mount_sd(PIN_SD_CS, spi_mutex) == ESP_OK);
    esp_err_t cfg_err = config_init(sd_ok ? spi_mutex : NULL);
    if (cfg_err != ESP_OK) {
        ESP_LOGE(TAG, "Config enforcement failed! Signaling error.");
        system_status_set(SYS_STATUS_SD_ERROR);
    }

    // 6. Inicializar e arrancar Wi-Fi (Uma única chamada, após o SD estar lido!)
    ESP_ERROR_CHECK(wifi_manager_init());
    ESP_ERROR_CHECK(wifi_manager_start());

    // 7. Apresentar Ecrã de Boot com valores dinâmicos do JSON (Pág. 4 do PDF)
    char topic_buf[64] = {0};
    char uuid_buf[40] = {0};
    config_get_telemetry_topic(topic_buf, sizeof(topic_buf));
    config_get_ble_uuid_base(uuid_buf, sizeof(uuid_buf));
    display_show_boot_screen(config_get_node_id(), topic_buf, uuid_buf);
    vTaskDelay(pdMS_TO_TICKS(1800)); // Mantém visível durante 1.8 segundos

    // 8. Serviço de Auditoria / Oplog (RF4)
    QueueHandle_t oplog_queue = xQueueCreate(OPLOG_QUEUE_LEN, sizeof(oplog_entry_t));
    assert(oplog_queue != NULL);
    ESP_ERROR_CHECK(oplog_init(oplog_queue));

    // 9. Inicializar Barramento de Distribuição de Amostras (sample_hub / Dispatcher)
    ESP_ERROR_CHECK(sample_hub_init(MSG_BUFFER_CAPACITY_SAMPLES));

    // Consumidor 1: Ecrã TFT (Fila com profundidade 2)
    QueueHandle_t display_queue = sample_hub_subscribe("display", DISPLAY_QUEUE_LEN);
    assert(display_queue != NULL);
    ESP_ERROR_CHECK(display_start(display_queue));

    // Consumidor 2: Cartão microSD (Fila com profundidade 16, se o cartão montou)
    if (sd_ok) {
        QueueHandle_t storage_queue = sample_hub_subscribe("storage", STORAGE_QUEUE_LEN);
        assert(storage_queue != NULL);
        ESP_ERROR_CHECK(storage_start_task(storage_queue, oplog_queue, spi_mutex));
        oplog_log(OPLOG_LEVEL_INFO, 1000, "EcoNode booted successfully");
    } else {
        ESP_LOGW(TAG, "Running without local storage (microSD absent).");
    }

    // Consumidor 3: Bluetooth Low Energy ESS (RF8 - Fila com profundidade 4)
    QueueHandle_t ble_queue = sample_hub_subscribe("ble", BLE_QUEUE_LEN);
    assert(ble_queue != NULL);
    ESP_ERROR_CHECK(ble_start(ble_queue));

    // Iniciar a tarefa Dispatcher (Single reader do Message Buffer)
    ESP_ERROR_CHECK(sample_hub_start());

    // 10. Inicializar Sensor DHT20 (RF1) - Período lido a cada ciclo da configuração
    if (dht20_init(PIN_I2C_SDA, PIN_I2C_SCL) == ESP_OK) {
        ESP_ERROR_CHECK(dht20_start_task(sample_hub_get_input()));
    } else {
        ESP_LOGE(TAG, "I2C bus/DHT20 initialization failed!");
        system_status_set(SYS_STATUS_SENSOR_ERROR);
    }

    ESP_LOGI(TAG, "=== EcoNode fully operational ===");
}