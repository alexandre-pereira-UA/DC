#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/message_buffer.h"
#include "esp_log.h"
#include "driver/spi_master.h"

#include "board_pins.h"
#include "dht20_sensor.h"
#include "sensor_data.h"
#include "status_led.h"
#include "display_mgr.h"

static const char *TAG = "MAIN_APP";

#define MSG_BUFFER_SIZE ((sizeof(sensor_sample_t) + 4) * 5)
static MessageBufferHandle_t s_sensor_msg_buffer = NULL;

static void consumer_task(void *pvParameters) {
    sensor_sample_t sample;

    while (1) {
        size_t received = xMessageBufferReceive(s_sensor_msg_buffer, &sample, sizeof(sample), portMAX_DELAY);
        if (received == sizeof(sensor_sample_t)) {
            status_led_set_state(LED_STATE_TRANSMISSION);

            display_update_sensor_data(sample.temperature, sample.humidity);

            ESP_LOGI(TAG, "Displayed: Temp=%.2f C | Hum=%.2f %%", sample.temperature, sample.humidity);

            vTaskDelay(pdMS_TO_TICKS(80));
            status_led_set_state(LED_STATE_NORMAL);
        }
    }
}

void app_main(void) {
    ESP_LOGI(TAG, "=== EcoNode Booting ===");

    ESP_ERROR_CHECK(status_led_init(PIN_STATUS_LED));
    status_led_set_state(LED_STATE_NORMAL);

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = PIN_SPI_MOSI,
        .miso_io_num = PIN_SPI_MISO,
        .sclk_io_num = PIN_SPI_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 160 * 80 * 2 + 8,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

    ESP_ERROR_CHECK(display_init());
    
    display_show_boot_screen(1022);
    vTaskDelay(pdMS_TO_TICKS(1500)); 

    display_update_status("OFF", "ADV");

    s_sensor_msg_buffer = xMessageBufferCreate(MSG_BUFFER_SIZE);
    ESP_ERROR_CHECK(dht20_init(PIN_I2C_SDA, PIN_I2C_SCL));
    ESP_ERROR_CHECK(dht20_start_task(s_sensor_msg_buffer, 2)); 

    xTaskCreate(consumer_task, "consumer_task", 4096, NULL, 5, NULL);

    ESP_LOGI(TAG, "EcoNode fully operational!");
}