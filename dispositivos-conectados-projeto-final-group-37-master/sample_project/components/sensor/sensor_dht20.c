#include "sensor_dht20.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "sample_data.h"
#include "system_status.h"
#include "oplog.h"
#include "config.h"
#include "seq_counter.h"
#include "timesync.h"
#include <stdio.h>

static const char *TAG = "DHT20";

#define DHT20_I2C_ADDR 0x38

static i2c_master_dev_handle_t s_dht20_handle = NULL;
static MessageBufferHandle_t s_msg_buffer = NULL;
static volatile uint32_t s_sampling_period_sec = 1;
static TaskHandle_t s_task_handle = NULL;

static uint8_t dht20_crc8(const uint8_t *data, size_t len) {
    uint8_t crc = 0xFF;                       
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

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

    if (rx[0] & 0x80) return ESP_ERR_NOT_FINISHED;            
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
    bool had_error = false;

    for (;;) {
        sensor_sample_t sample = {
            .format_version = SENSOR_DATA_FORMAT_VERSION,
            .uptime_ms = esp_timer_get_time() / 1000,
            .utc_ms = 0,
            .seq = seq_counter_next(),
        };
        if (timesync_get_utc_ms(&sample.utc_ms)) {
            sample.flags |= SAMPLE_FLAG_TIME_VALID;
        }

        esp_err_t err = dht20_measure(&sample.temperature, &sample.humidity);
        if (err == ESP_OK) {
            sample.flags |= SAMPLE_FLAG_VALID;
            if (had_error) {
                had_error = false;
                system_status_clear(SYS_STATUS_SENSOR_ERROR);
                oplog_log(OPLOG_LEVEL_INFO, OPLOG_SENSOR_RECOVERED, "DHT20 sensor recovered");
            }
        } else {
            sample.temperature = 0.0f;
            sample.humidity = 0.0f;
            if (!had_error) {
                had_error = true;
                system_status_set(SYS_STATUS_SENSOR_ERROR);
                oplog_log(OPLOG_LEVEL_ERROR, OPLOG_SENSOR_FAILED, "DHT20 read failed - sensor offline");
            }
            ESP_LOGW(TAG, "Measurement #%lu failed: %s", (unsigned long)sample.seq, esp_err_to_name(err));
        }

        size_t sent = xMessageBufferSend(s_msg_buffer, &sample, sizeof(sample), 0);
        if (sent != sizeof(sample)) {
            ESP_LOGW(TAG, "Message Buffer full, dropping sample #%lu", (unsigned long)sample.seq);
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
        system_status_set(SYS_STATUS_SENSOR_ERROR); 
        return ESP_OK; 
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
    uint32_t first_seq = 0;
    esp_err_t err = seq_counter_init(&first_seq);
    if (err != ESP_OK) return err;
    char msg[64];
    snprintf(msg, sizeof(msg), "Boot: seq resumes at %lu", (unsigned long)first_seq);
    oplog_log(OPLOG_LEVEL_INFO, OPLOG_SEQ_RESUMED, msg);
    return (xTaskCreate(sensor_task, "sensor_task", 4096, NULL, 6, &s_task_handle) == pdPASS) ? ESP_OK : ESP_FAIL;
}