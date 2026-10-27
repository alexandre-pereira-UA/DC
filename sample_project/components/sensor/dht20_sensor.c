#include "dht20_sensor.h"
#include "sensor_data.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "DHT20";

#define DHT20_I2C_ADDR 0x38

static i2c_master_dev_handle_t s_dht20_handle = NULL;
static MessageBufferHandle_t s_msg_buffer = NULL;
static volatile uint32_t s_sampling_period_sec = 1; // Default 1s [1..3600]
static TaskHandle_t s_task_handle = NULL;

static uint8_t dht20_crc8(const uint8_t *data, size_t len) {
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80) ? ((crc << 1) ^ 0x31) : (crc << 1);
        }
    }
    return crc;
}

static void sensor_task(void *arg) {
    vTaskDelay(pdMS_TO_TICKS(120)); // Espera inicial de boot do sensor
    TickType_t last_wake_time = xTaskGetTickCount();
    uint32_t sample_counter = 0;

    while (1) {
        int64_t now_ms = esp_timer_get_time() / 1000;

        // Disparo da medição
        uint8_t trigger_cmd[3] = {0xAC, 0x33, 0x00};
        esp_err_t err = i2c_master_transmit(s_dht20_handle, trigger_cmd, sizeof(trigger_cmd), 100);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "I2C transmit trigger failed");
            goto wait_next;
        }

        vTaskDelay(pdMS_TO_TICKS(80)); // Tempo de conversão do DHT20

        uint8_t rx_data[7] = {0};
        err = i2c_master_receive(s_dht20_handle, rx_data, sizeof(rx_data), 100);
        if (err != ESP_OK || (rx_data[0] & 0x80) || dht20_crc8(rx_data, 6) != rx_data[6]) {
            ESP_LOGW(TAG, "Sensor busy, read error or invalid CRC");
            goto wait_next;
        }

        // Conversão dos dados de 20 bits
        uint32_t s_rh = ((uint32_t)rx_data[1] << 12) | ((uint32_t)rx_data[2] << 4) | ((uint32_t)rx_data[3] >> 4);
        uint32_t s_t  = (((uint32_t)rx_data[3] & 0x0F) << 16) | ((uint32_t)rx_data[4] << 8) | (uint32_t)rx_data[5];

        sensor_sample_t sample = {
            .format_version = SENSOR_DATA_FORMAT_VERSION,
            .timestamp_ms = now_ms,
            .counter = sample_counter++,
            .humidity = ((float)s_rh / 1048576.0f) * 100.0f,
            .temperature = ((float)s_t / 1048576.0f) * 200.0f - 50.0f
        };

        // Envio para o Message Buffer (Requisito da tarefa de aquisição)
        size_t bytes_sent = xMessageBufferSend(s_msg_buffer, &sample, sizeof(sample), 0);
        if (bytes_sent != sizeof(sample)) {
            ESP_LOGW(TAG, "Message Buffer full! Dropping sample #%lu", (unsigned long)sample.counter);
        }

wait_next:
        // Suporta períodos de 1 s até 3600 s sem overflow
        vTaskDelayUntil(&last_wake_time, pdMS_TO_TICKS(s_sampling_period_sec * 1000));
    }
}

esp_err_t dht20_init(int sda_pin, int scl_pin) {
    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = scl_pin,
        .sda_io_num = sda_pin,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = false,
    };
    i2c_master_bus_handle_t bus_handle;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus_handle));

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DHT20_I2C_ADDR,
        .scl_speed_hz = 100000,
    };
    return i2c_master_bus_add_device(bus_handle, &dev_cfg, &s_dht20_handle);
}

esp_err_t dht20_set_period(uint32_t period_seconds) {
    if (period_seconds < 1 || period_seconds > 3600) {
        return ESP_ERR_INVALID_ARG;
    }
    s_sampling_period_sec = period_seconds;
    ESP_LOGI(TAG, "Sampling period set to %lu seconds", (unsigned long)period_seconds);
    return ESP_OK;
}

esp_err_t dht20_start_task(MessageBufferHandle_t msg_buffer, uint32_t period_seconds) {
    s_msg_buffer = msg_buffer;
    dht20_set_period(period_seconds);
    BaseType_t res = xTaskCreate(sensor_task, "sensor_task", 4096, NULL, 6, &s_task_handle);
    return (res == pdPASS) ? ESP_OK : ESP_FAIL;
}