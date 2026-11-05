#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/message_buffer.h"
#include "esp_log.h"
#include "driver/spi_master.h"

#include "board_pins.h"
#include "sensor_dht20.h"
#include "sensor_data.h"
#include "status_led.h"
#include "display.h"
#include "config_manager.h"
#include "storage.h"
#include "dispatcher.h"
#include "network.h"
#include "ble_services.h"

static const char *TAG = "MAIN_APP";

#define MSG_BUFFER_SIZE ((sizeof(sensor_sample_t) + 4) * 5)
static MessageBufferHandle_t s_sensor_msg_buffer = NULL;

static void display_consumer_task(void *pvParameters) {
    QueueHandle_t q = pvParameters;
    sensor_sample_t sample;
    while (1) {
        while (xQueueReceive(q, &sample, portMAX_DELAY) == pdTRUE) {
            display_update_sensor_data(sample.temperature, sample.humidity);
            ESP_LOGI(TAG, "Sample #%lu: Temp=%.2f C | Hum=%.2f %%",
                     (unsigned long)sample.counter, sample.temperature, sample.humidity);
        }
    }
}
static void storage_consumer_task(void *pvParameters) {
    QueueHandle_t q = pvParameters; sensor_sample_t sample;
    while (xQueueReceive(q, &sample, portMAX_DELAY) == pdTRUE) (void)storage_append_sample(&sample);
}
static void network_consumer_task(void *pvParameters) {
    QueueHandle_t q = pvParameters; sensor_sample_t sample;
    while (xQueueReceive(q, &sample, portMAX_DELAY) == pdTRUE) {
        (void)network_publish_sample(&sample);
        (void)ble_services_update(&sample);
    }
}

void app_main(void) {
    ESP_LOGI(TAG, "=== EcoNode Booting ===");

    ESP_ERROR_CHECK(status_led_init(PIN_STATUS_LED));
    status_led_set_state(LED_STATE_NORMAL);
    econode_config_t config;

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = PIN_SPI_MOSI,
        .miso_io_num = PIN_SPI_MISO,
        .sclk_io_num = PIN_SPI_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 160 * 80 * 2 + 8,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

    (void)storage_init(PIN_SD_CS);
    (void)config_manager_load(&config);

    ESP_ERROR_CHECK(display_init());
    
    display_show_boot_screen(config.node_id);
    vTaskDelay(pdMS_TO_TICKS(1500)); 

    display_update_status("OFF", "ADV");

    s_sensor_msg_buffer = xMessageBufferCreate(MSG_BUFFER_SIZE);
    QueueHandle_t display_queue = xQueueCreate(8, sizeof(sensor_sample_t));
    QueueHandle_t storage_queue = xQueueCreate(16, sizeof(sensor_sample_t));
    QueueHandle_t network_queue = xQueueCreate(8, sizeof(sensor_sample_t));
    if (!s_sensor_msg_buffer || !display_queue || !storage_queue || !network_queue) {
        ESP_LOGE(TAG, "Unable to allocate acquisition fan-out buffers");
        return;
    }
    (void)network_start(&config);
    (void)ble_services_start();
    dispatcher_sink_t sinks[] = {{display_queue}, {storage_queue}, {network_queue}};
    ESP_ERROR_CHECK(dispatcher_start(s_sensor_msg_buffer, sinks, sizeof(sinks) / sizeof(sinks[0])));
    esp_err_t sensor_status = dht20_init(PIN_I2C_SDA, PIN_I2C_SCL);
    if (sensor_status == ESP_OK) {
        ESP_ERROR_CHECK(dht20_start_task(s_sensor_msg_buffer, config.sampling_period_s));
    } else {
        status_led_set_state(LED_STATE_ERROR);
        ESP_LOGW(TAG, "DHT20 unavailable (%s); services remain available", esp_err_to_name(sensor_status));
    }

    xTaskCreate(display_consumer_task, "display_consumer", 4096, display_queue, 4, NULL);
    xTaskCreate(storage_consumer_task, "storage_consumer", 3072, storage_queue, 3, NULL);
    xTaskCreate(network_consumer_task, "network_consumer", 4096, network_queue, 3, NULL);

    ESP_LOGI(TAG, "EcoNode fully operational!");
}