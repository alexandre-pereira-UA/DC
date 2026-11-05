#include "sensor_dht20.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "sample_data.h"
#include "system_status.h"
#include "oplog.h"
#include "config.h"

static const char *TAG = "DHT20";

#define DHT20_I2C_ADDR 0x38

static i2c_master_dev_handle_t s_dht20_handle = NULL;
static MessageBufferHandle_t s_msg_buffer = NULL;
static volatile uint32_t s_sampling_period_sec = 1;
static TaskHandle_t s_task_handle = NULL;

static uint8_t dht20_crc8(const uint8_t *data, size_t len) {
    uint8_t crc = 0xFF;                       /* poly 1 + x^4 + x^5 + x^8 */
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

/* Manufacturer routine to re-initialize one register (0x1B, 0x1C or 0x1E) */
static esp_err_t dht20_reset_register(uint8_t reg) {
    uint8_t cmd[3] = {reg, 0x00, 0x00};
    uint8_t rx[3] = {0};
    esp_err_t err = i2c_master_transmit(s_dht20_handle, cmd, sizeof(cmd), 100);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(5));
    err = i2c_master_receive(s_dht20_handle, rx, sizeof(rx), 100);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(10));
    uint8_t wr[3] = {(uint8_t)(0xB0 | reg), rx[1], rx[2]};
    return i2c_master_transmit(s_dht20_handle, wr, sizeof(wr), 100);
}

static esp_err_t dht20_measure(float *temp, float *hum) {
    const uint8_t trigger[3] = {0xAC, 0x33, 0x00};
    vTaskDelay(pdMS_TO_TICKS(10));
    esp_err_t err = i2c_master_transmit(s_dht20_handle, trigger, sizeof(trigger), 100);
    if (err != ESP_OK) return err;

    vTaskDelay(pdMS_TO_TICKS(80));
    uint8_t rx[7] = {0};
    err = i2c_master_receive(s_dht20_handle, rx, sizeof(rx), 100);
    if (err != ESP_OK) return err;

    if (rx[0] & 0x80) return ESP_ERR_NOT_FINISHED;            /* sensor still busy */
    if (dht20_crc8(rx, 6) != rx[6]) return ESP_ERR_INVALID_CRC;

    uint32_t s_rh = ((uint32_t)rx[1] << 12) | ((uint32_t)rx[2] << 4) | (rx[3] >> 4);
    uint32_t s_t  = ((uint32_t)(rx[3] & 0x0F) << 16) | ((uint32_t)rx[4] << 8) | rx[5];
    *hum  = ((float)s_rh / 1048576.0f) * 100.0f;
    *temp = ((float)s_t  / 1048576.0f) * 200.0f - 50.0f;
    return ESP_OK;
}

static void sensor_task(void *arg) {
    vTaskDelay(pdMS_TO_TICKS(120));
    TickType_t last_wake_time = xTaskGetTickCount();
    uint32_t attempt = 0;
    bool had_error = false;

    for (;;) {
        sensor_sample_t sample = {
            .format_version = SENSOR_DATA_FORMAT_VERSION,
            .timestamp_ms = esp_timer_get_time() / 1000,
            .counter = attempt++,
        };

        esp_err_t err = dht20_measure(&sample.temperature, &sample.humidity);
        if (err == ESP_OK) {
            sample.flags = SAMPLE_FLAG_VALID; // Amostra válida!
            if (had_error) {
                had_error = false;
                system_status_clear(SYS_STATUS_SENSOR_ERROR);
                oplog_log(OPLOG_LEVEL_INFO, 2000, "DHT20 sensor recovered");
            }
        } else {
            sample.flags = 0; // Medição inválida
            sample.temperature = 0.0f;
            sample.humidity = 0.0f;
            if (!had_error) {
                had_error = true;
                system_status_set(SYS_STATUS_SENSOR_ERROR);
                oplog_log(OPLOG_LEVEL_ERROR, 2001, "DHT20 read failed - sensor offline");
            }
            ESP_LOGW(TAG, "Measurement #%lu failed: %s", (unsigned long)sample.counter, esp_err_to_name(err));
        }

        // Envia SEMPRE a amostra para o Message Buffer (para o Display e Storage mostrarem "ERR")
        size_t sent = xMessageBufferSend(s_msg_buffer, &sample, sizeof(sample), 0);
        if (sent != sizeof(sample)) {
            ESP_LOGW(TAG, "Message Buffer full, dropping sample #%lu", (unsigned long)sample.counter);
        }

        uint32_t period_sec = config_get_sampling_period();

        if (xTaskDelayUntil(&last_wake_time, pdMS_TO_TICKS(period_sec * 1000u)) == pdFALSE) {
            ESP_LOGW(TAG, "Sampling period exceeded");
        }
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
    esp_err_t ret = i2c_new_master_bus(&bus_cfg, &bus_handle);
    if (ret != ESP_OK) return ret;

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DHT20_I2C_ADDR,
        .scl_speed_hz = 100000,
    };
    ret = i2c_master_bus_add_device(bus_handle, &dev_cfg, &s_dht20_handle);
    if (ret != ESP_OK) return ret;

    vTaskDelay(pdMS_TO_TICKS(100));
    uint8_t status = 0;
    ret = i2c_master_receive(s_dht20_handle, &status, 1, 100);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "DHT20 not detected at boot (sensor offline). Task will retry dynamically.");
        system_status_set(SYS_STATUS_SENSOR_ERROR); // Acende o LED Vermelho logo no arranque!
        return ESP_OK; // Devolve ESP_OK para o app_main continuar e criar a sensor_task
    }

    if ((status & 0x18) != 0x18) {
        ESP_LOGW(TAG, "Status 0x%02X: re-initializing registers", status);
        const uint8_t regs[3] = {0x1B, 0x1C, 0x1E};
        for (int i = 0; i < 3; i++) {
            if (dht20_reset_register(regs[i]) != ESP_OK) {
                ESP_LOGE(TAG, "Register 0x%02X init failed", regs[i]);
                system_status_set(SYS_STATUS_SENSOR_ERROR);
                break;
            }
        }
    }
    return ESP_OK;
}

esp_err_t dht20_set_period(uint32_t period_seconds) {
    if (period_seconds < 1 || period_seconds > 3600) {
        return ESP_ERR_INVALID_ARG;
    }
    s_sampling_period_sec = period_seconds;
    ESP_LOGI(TAG, "Sampling period set to %lu seconds", (unsigned long)period_seconds);
    return ESP_OK;
}

esp_err_t dht20_start_task(MessageBufferHandle_t msg_buffer) {
    s_msg_buffer = msg_buffer;
    return (xTaskCreate(sensor_task, "sensor_task", 4096, NULL, 6, &s_task_handle) == pdPASS) ? ESP_OK : ESP_FAIL;
}