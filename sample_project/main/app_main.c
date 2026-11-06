#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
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

static const char *TAG = "MAIN_APP";

#define MSG_BUFFER_CAPACITY_SAMPLES  5
#define DISPLAY_QUEUE_LEN            2
#define STORAGE_QUEUE_LEN            16
#define OPLOG_QUEUE_LEN              16

void app_main(void) {
    ESP_LOGI(TAG, "=== EcoNode Booting ===");
    ESP_LOGI(TAG, "=== FIRMWARE BUILD %s %s ===", __DATE__, __TIME__);

    // 1. Estado Partilhado
    ESP_ERROR_CHECK(system_status_init());

    // 2. LED de Estado (RF3): self-test de arranque e tarefa contínua
    ESP_ERROR_CHECK(status_led_init(PIN_STATUS_LED));
    status_led_selftest();
    ESP_ERROR_CHECK(status_led_start_task());
    status_led_demo_button_start(PIN_BUTTON_BOOT); // Botão BOOT cicla Amarelo/Azul

    // 3. Barramento SPI partilhado + Mutex (ADR 0002)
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

    // 4. Inicializar Ecrã TFT ST7735
    display_set_spi_mutex(spi_mutex);
    ESP_ERROR_CHECK(display_init());

    // 5. Montar MicroSD e Inicializar Configuração JSON (RF7)
    bool sd_ok = (storage_mount_sd(PIN_SD_CS, spi_mutex) == ESP_OK);
    esp_err_t cfg_err = config_init(sd_ok ? spi_mutex : NULL);
    if (cfg_err != ESP_OK) {
        system_status_set(SYS_STATUS_SD_ERROR); // Acende o LED Vermelho se o JSON for inválido!
        ESP_LOGE(TAG, "Configuration enforcing failed!");
    }

    char topic_buf[64];
    char uuid_buf[40];
    config_get_telemetry_topic(topic_buf, sizeof(topic_buf));
    config_get_ble_uuid_base(uuid_buf, sizeof(uuid_buf));
    display_show_boot_screen(config_get_node_id(), topic_buf, uuid_buf);
    vTaskDelay(pdMS_TO_TICKS(1800));

    // 7. Serviço de Auditoria (RF4)
    QueueHandle_t oplog_queue = xQueueCreate(OPLOG_QUEUE_LEN, sizeof(oplog_entry_t));
    assert(oplog_queue != NULL);
    ESP_ERROR_CHECK(oplog_init(oplog_queue));

    // 8. Distribuição de Dados (sample_hub)
    ESP_ERROR_CHECK(sample_hub_init(MSG_BUFFER_CAPACITY_SAMPLES));

    QueueHandle_t display_queue = sample_hub_subscribe("display", DISPLAY_QUEUE_LEN);
    assert(display_queue != NULL);
    ESP_ERROR_CHECK(display_start(display_queue));

    if (sd_ok) {
        QueueHandle_t storage_queue = sample_hub_subscribe("storage", STORAGE_QUEUE_LEN);
        assert(storage_queue != NULL);
        ESP_ERROR_CHECK(storage_start_task(storage_queue, oplog_queue, spi_mutex));
        oplog_log(OPLOG_LEVEL_INFO, 1000, "EcoNode started with JSON configuration");
    }

    ESP_ERROR_CHECK(sample_hub_start());

    if (dht20_init(PIN_I2C_SDA, PIN_I2C_SCL) == ESP_OK) {
        ESP_ERROR_CHECK(dht20_start_task(sample_hub_get_input()));
    } else {
        ESP_LOGE(TAG, "I2C bus/DHT20 init failed");
        system_status_set(SYS_STATUS_SENSOR_ERROR);
    }
}