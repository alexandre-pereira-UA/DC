#include "sensor_dht20.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_event.h"
#include "sample_data.h"
#include "system_status.h"
#include "oplog.h"
#include "config.h"
#include "seq_counter.h"
#include "timesync.h"
#include <stdio.h>

static const char *TAG = "DHT20";

#define DHT20_I2C_ADDR            0x38
#define DHT20_I2C_TIMEOUT_MS      100
#define DHT20_POWER_ON_DELAY_MS   100   
#define DHT20_MEASURE_DELAY_MS    80    
#define DHT20_STATUS_CALIBRATED   0x18
#define DHT20_HEALTH_CHECK_MS     10000  
#define DHT20_PROBE_TIMEOUT_MS    50

static i2c_master_dev_handle_t s_dht20_handle = NULL;
static MessageBufferHandle_t s_msg_buffer = NULL;
static TaskHandle_t s_task_handle = NULL;
static i2c_master_bus_handle_t s_bus_handle = NULL;   
static bool s_had_error = false;                      

// Calcula o valor usado para verificar se os dados recebidos estão corretos.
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

// Lê e grava novamente os dados de um registo do sensor.
static esp_err_t dht20_reset_register(uint8_t reg) {
    uint8_t cmd[3] = {reg, 0x00, 0x00};
    uint8_t rx[3] = {0};
    esp_err_t err = i2c_master_transmit(s_dht20_handle, cmd, sizeof(cmd), DHT20_I2C_TIMEOUT_MS);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(5));
    err = i2c_master_receive(s_dht20_handle, rx, sizeof(rx), DHT20_I2C_TIMEOUT_MS);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(10));
    uint8_t wr[3] = {(uint8_t)(0xB0 | reg), rx[1], rx[2]};
    return i2c_master_transmit(s_dht20_handle, wr, sizeof(wr), DHT20_I2C_TIMEOUT_MS);
}

// Verifica se o sensor está pronto e prepara os registos, se necessário.
static esp_err_t dht20_check_and_init(void) {
    uint8_t status = 0;
    esp_err_t err = i2c_master_receive(s_dht20_handle, &status, 1, DHT20_I2C_TIMEOUT_MS);
    if (err != ESP_OK) return err;

    if ((status & DHT20_STATUS_CALIBRATED) != DHT20_STATUS_CALIBRATED) {
        ESP_LOGW(TAG, "Status 0x%02X: re-initialising registers", status);
        const uint8_t regs[3] = {0x1B, 0x1C, 0x1E};
        for (int i = 0; i < 3; i++) {
            err = dht20_reset_register(regs[i]);
            if (err != ESP_OK) return err;
        }
    }
    return ESP_OK;
}

// Pede uma medição ao sensor e converte os valores recebidos.
static esp_err_t dht20_measure(float *temp, float *hum) {
    const uint8_t trigger[3] = {0xAC, 0x33, 0x00};
    vTaskDelay(pdMS_TO_TICKS(10));
    esp_err_t err = i2c_master_transmit(s_dht20_handle, trigger, sizeof(trigger), DHT20_I2C_TIMEOUT_MS);
    if (err != ESP_OK) return err;

    vTaskDelay(pdMS_TO_TICKS(DHT20_MEASURE_DELAY_MS));
    uint8_t rx[7] = {0};
    err = i2c_master_receive(s_dht20_handle, rx, sizeof(rx), DHT20_I2C_TIMEOUT_MS);
    if (err != ESP_OK) return err;

    if (rx[0] & 0x80) return ESP_ERR_NOT_FINISHED;
    if (dht20_crc8(rx, 6) != rx[6]) return ESP_ERR_INVALID_CRC;

    uint32_t raw_hum  = ((uint32_t)rx[1] << 12) | ((uint32_t)rx[2] << 4) | (rx[3] >> 4);
    uint32_t raw_temp = ((uint32_t)(rx[3] & 0x0F) << 16) | ((uint32_t)rx[4] << 8) | rx[5];
    *hum  = ((float)raw_hum  / 1048576.0f) * 100.0f;
    *temp = ((float)raw_temp / 1048576.0f) * 200.0f - 50.0f;
    return ESP_OK;
}

// Devolve o tempo de espera entre medições definido na configuração.
static TickType_t sampling_period_ticks(void) {
    return pdMS_TO_TICKS(config_get_sampling_period() * 1000u);   
}

// Avisa a tarefa do sensor quando a configuração muda.
static void on_config_changed(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg; (void)base; (void)id; (void)data;
    if (s_task_handle) {
        xTaskNotifyGive(s_task_handle);
    }
}

// Marca o sensor como avariado e regista o erro.
static void mark_sensor_error(const char *why) {
    if (!s_had_error) {
        s_had_error = true;
        system_status_set(SYS_STATUS_SENSOR_ERROR);
        oplog_log(OPLOG_LEVEL_ERROR, OPLOG_SENSOR_FAILED, why);
    }
}


// Verifica se o sensor responde e limpa o erro quando volta a funcionar.
static void sensor_health_check(void) {
    esp_err_t err = i2c_master_probe(s_bus_handle, DHT20_I2C_ADDR, DHT20_PROBE_TIMEOUT_MS);
    if (err != ESP_OK) {
        if (!s_had_error) ESP_LOGW(TAG, "Health check: DHT20 not responding (%s)", esp_err_to_name(err));
        mark_sensor_error("DHT20 not responding (health check)");
    } else if (s_had_error && dht20_check_and_init() == ESP_OK) {
        s_had_error = false;
        system_status_clear(SYS_STATUS_SENSOR_ERROR);
        oplog_log(OPLOG_LEVEL_INFO, OPLOG_SENSOR_RECOVERED, "DHT20 sensor recovered (health check)");
        ESP_LOGI(TAG, "Health check: DHT20 back");
    }
}

// Espera pela próxima medição e verifica periodicamente o estado do sensor.
static void wait_for_next_sample(TickType_t *next_sample, TickType_t last_sample) {
    TickType_t next_check = xTaskGetTickCount() + pdMS_TO_TICKS(DHT20_HEALTH_CHECK_MS);
    for (;;) {
        TickType_t now = xTaskGetTickCount();
        int32_t remaining = (int32_t)(*next_sample - now);
        if (remaining <= 0) return;
        int32_t to_check = (int32_t)(next_check - now);
        if (to_check <= 0) {                             
            sensor_health_check();
            next_check = xTaskGetTickCount() + pdMS_TO_TICKS(DHT20_HEALTH_CHECK_MS);
            continue;
        }
        TickType_t wait = (TickType_t)((remaining < to_check) ? remaining : to_check);
        if (ulTaskNotifyTake(pdTRUE, wait) > 0) {
            TickType_t new_next = last_sample + sampling_period_ticks();
            if (new_next != *next_sample) {              
                *next_sample = new_next;
                ESP_LOGI(TAG, "Sampling period changed to %lu s", (unsigned long)config_get_sampling_period());
            }
        }
    }
}

// Lê o sensor, guarda a hora e o número da medição e envia os dados.
static void sensor_task(void *arg) {
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(DHT20_POWER_ON_DELAY_MS));

    s_had_error = (system_status_get() & SYS_STATUS_SENSOR_ERROR) != 0;
    TickType_t last_sample = xTaskGetTickCount();
    TickType_t next_sample = last_sample;             

    for (;;) {
        wait_for_next_sample(&next_sample, last_sample);
        last_sample = next_sample;                     

        sensor_sample_t sample = {
            .format_version = SENSOR_DATA_FORMAT_VERSION,
            .uptime_ms = esp_timer_get_time() / 1000,
            .utc_ms = 0,
            .seq = seq_counter_next(),                
            .flags = 0,
        };

        if (timesync_get_utc_ms(&sample.utc_ms)) {
            sample.flags |= SAMPLE_FLAG_TIME_VALID;
        }

        if (s_had_error) {
            dht20_check_and_init();
        }

        esp_err_t err = dht20_measure(&sample.temperature, &sample.humidity);
        if (err == ESP_OK) {
            sample.flags |= SAMPLE_FLAG_VALID;         
            if (s_had_error) {
                s_had_error = false;
                system_status_clear(SYS_STATUS_SENSOR_ERROR);
                oplog_log(OPLOG_LEVEL_INFO, OPLOG_SENSOR_RECOVERED, "DHT20 sensor recovered");
            }
        } else {
            sample.temperature = 0.0f;
            sample.humidity = 0.0f;
            mark_sensor_error("DHT20 read failed - sensor offline");
            ESP_LOGW(TAG, "Measurement seq %lu failed: %s", (unsigned long)sample.seq, esp_err_to_name(err));
        }

        if (sample.flags & SAMPLE_FLAG_VALID) {
            ESP_LOGI(TAG, "seq=%lu uptime=%lld ms utc=%lld ms flags=0x%02X | T=%.2f C  H=%.2f %%",
                     (unsigned long)sample.seq, (long long)sample.uptime_ms,
                     (long long)sample.utc_ms, sample.flags,
                     sample.temperature, sample.humidity);
        } else {
            ESP_LOGW(TAG, "seq=%lu uptime=%lld ms utc=%lld ms flags=0x%02X | T=ERR  H=ERR",
                     (unsigned long)sample.seq, (long long)sample.uptime_ms,
                     (long long)sample.utc_ms, sample.flags);
        }

        size_t sent = xMessageBufferSend(s_msg_buffer, &sample, sizeof(sample), 0);
        if (sent != sizeof(sample)) {
            ESP_LOGW(TAG, "Message Buffer full, dropping seq %lu", (unsigned long)sample.seq);
        }

        next_sample = last_sample + sampling_period_ticks();
        if ((int32_t)(xTaskGetTickCount() - next_sample) >= 0) {
            ESP_LOGW(TAG, "Sampling period exceeded");
            next_sample = xTaskGetTickCount();
        }
    }
}

// Cria a ligação I2C e verifica se o sensor está pronto.
esp_err_t dht20_init(int sda_pin, int scl_pin) {
    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = scl_pin,
        .sda_io_num = sda_pin,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = false,
    };
    esp_err_t ret = i2c_new_master_bus(&bus_cfg, &s_bus_handle);
    if (ret != ESP_OK) return ret;

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DHT20_I2C_ADDR,
        .scl_speed_hz = 100000,
    };
    ret = i2c_master_bus_add_device(s_bus_handle, &dev_cfg, &s_dht20_handle);
    if (ret != ESP_OK) return ret;

    vTaskDelay(pdMS_TO_TICKS(DHT20_POWER_ON_DELAY_MS));
    if (dht20_check_and_init() != ESP_OK) {
        ESP_LOGW(TAG, "DHT20 not ready at boot: the task will retry");
        system_status_set(SYS_STATUS_SENSOR_ERROR);
    }
    return ESP_OK;
}

// Prepara o contador e inicia a tarefa que faz as medições.
esp_err_t dht20_start_task(MessageBufferHandle_t msg_buffer) {
    if (msg_buffer == NULL) return ESP_ERR_INVALID_ARG;
    s_msg_buffer = msg_buffer;

    uint32_t first_seq = 0;
    esp_err_t err = seq_counter_init(&first_seq);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "seq_counter_init failed: %s", esp_err_to_name(err));
        return err;
    }
    char msg[64];
    snprintf(msg, sizeof(msg), "Boot: seq resumes at %lu", (unsigned long)first_seq);
    oplog_log(OPLOG_LEVEL_INFO, OPLOG_SEQ_RESUMED, msg);

    if (xTaskCreate(sensor_task, "sensor_task", 4096, NULL, 6, &s_task_handle) != pdPASS) {
        return ESP_FAIL;
    }
    return esp_event_handler_register(CONFIG_EVENT, CONFIG_EVENT_CHANGED, on_config_changed, NULL);
}