#include "storage.h"
#include "sample_data.h"
#include "oplog.h"
#include "system_status.h"
#include "esp_vfs_fat.h"
#include "driver/sdspi_host.h"
#include "sdmmc_cmd.h"
#include "esp_log.h"
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

static const char *TAG = "STORAGE";

#define MIN_FREE_SPACE_MB           5
#define AUDIT_LOG_FORMAT_VERSION    1

static sdmmc_card_t *s_card = NULL;
static SemaphoreHandle_t s_spi_mutex = NULL;
static QueueHandle_t s_sample_queue = NULL;
static QueueHandle_t s_log_queue = NULL;

esp_err_t storage_get_free_space_mb(uint32_t *total_mb, uint32_t *free_mb) {
    uint64_t total_bytes = 0;
    uint64_t free_bytes = 0;

    // Função nativa do ESP-IDF para obter espaço real em FatFS
    esp_err_t ret = esp_vfs_fat_info(MOUNT_POINT, &total_bytes, &free_bytes);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "esp_vfs_fat_info failed: %s", esp_err_to_name(ret));
        return ret;
    }

    if (total_mb) *total_mb = (uint32_t)(total_bytes / (1024 * 1024));
    if (free_mb)  *free_mb  = (uint32_t)(free_bytes / (1024 * 1024));
    return ESP_OK;
}

/* Opens, writes one line and closes. Every return value is checked. */
static bool append_line(const char *path, const char *line) {
    FILE *f = fopen(path, "a");
    if (f == NULL) {
        ESP_LOGE(TAG, "fopen(%s) failed: %s", path, strerror(errno));
        return false;
    }
    bool ok = (fputs(line, f) >= 0);
    if (fclose(f) != 0) {
        ok = false;
    }
    if (!ok) {
        ESP_LOGE(TAG, "Write to %s failed: %s", path, strerror(errno));
    }
    return ok;
}

static bool ensure_file_with_header(const char *path, const char *header) {
    struct stat st;
    if (stat(path, &st) == 0) {
        return true;
    }
    FILE *f = fopen(path, "w");
    if (f == NULL) {
        ESP_LOGE(TAG, "Cannot create %s: %s", path, strerror(errno));
        return false;
    }
    bool ok = (fputs(header, f) >= 0);
    if (fclose(f) != 0) ok = false;
    if (ok) ESP_LOGI(TAG, "Created %s", path);
    return ok;
}

static void mark_write_result(bool ok) {
    if (ok) system_status_clear(SYS_STATUS_SD_ERROR);
    else    system_status_set(SYS_STATUS_SD_ERROR);   /* red LED */
}

static void storage_task(void *pvParameters) {
    sensor_sample_t sample;
    oplog_entry_t log_entry;
    uint32_t free_mb = 1000;
    uint32_t total_mb = 0;
    uint32_t sample_write_count = 0;
    bool sd_full = false;
    char line[160];

    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) == pdTRUE) {
        bool ok = ensure_file_with_header(CSV_FILE_PATH, "format_version,timestamp_ms,counter,temp_c,hum_pct\n");
        ok = ensure_file_with_header(LOG_FILE_PATH, "format_version,timestamp_ms,level,code,message\n") && ok;
        mark_write_result(ok);
        if (storage_get_free_space_mb(&total_mb, &free_mb) == ESP_OK) {
            ESP_LOGI(TAG, "microSD Ready: Total=%lu MB, Free=%lu MB", (unsigned long)total_mb, (unsigned long)free_mb);
        } else {
            free_mb = 1000;
        }
        xSemaphoreGive(s_spi_mutex);
    }

    for (;;) {
        /* 1. Drenar entradas de auditoria (oplog) */
        while (xQueueReceive(s_log_queue, &log_entry, 0) == pdTRUE) {
            const char *lvl = (log_entry.level == OPLOG_LEVEL_INFO) ? "INFO" :
                              (log_entry.level == OPLOG_LEVEL_WARN) ? "WARN" : "ERROR";
            char msg[sizeof(log_entry.message)];
            for (size_t i = 0; i < sizeof(msg); i++) {
                char c = log_entry.message[i];
                msg[i] = (c == '"' || c == '\n' || c == '\r') ? ' ' : c;
            }
            msg[sizeof(msg) - 1] = '\0';

            // Formatação correta com os dados da entrada de log:
            snprintf(line, sizeof(line), "%d,%lld,%s,%u,\"%s\"\n", 
                     AUDIT_LOG_FORMAT_VERSION,
                     (long long)log_entry.timestamp_ms, 
                     lvl, 
                     (unsigned)log_entry.event_code, 
                     msg);

            if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
                bool ok = append_line(LOG_FILE_PATH, line);
                xSemaphoreGive(s_spi_mutex);
                mark_write_result(ok);
            } else {
                ESP_LOGW(TAG, "SPI mutex timeout, audit entry %u lost", (unsigned)log_entry.event_code);
            }
        }

        /* 2. Processar nova amostra do sensor */
        if (xQueueReceive(s_sample_queue, &sample, pdMS_TO_TICKS(100)) != pdTRUE) {
            continue;
        }

        if ((++sample_write_count % 30) == 0) {
            if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
                storage_get_free_space_mb(NULL, &free_mb);
                xSemaphoreGive(s_spi_mutex);
            }
        }

        if (free_mb < MIN_FREE_SPACE_MB) {
            if (!sd_full) {
                sd_full = true;
                system_status_set(SYS_STATUS_SD_FULL);
                ESP_LOGE(TAG, "microSD FULL (< %d MB): CSV logging suspended", MIN_FREE_SPACE_MB);
                oplog_log(OPLOG_LEVEL_ERROR, 1001, "SD full: CSV logging suspended");
            }
            continue;
        }
        if (sd_full) {
            sd_full = false;
            system_status_clear(SYS_STATUS_SD_FULL);
            oplog_log(OPLOG_LEVEL_INFO, 1003, "SD space recovered: CSV logging resumed");
        }

        // Se a amostra tiver erro (flag válida = 0), deixa os campos numéricos vazios no CSV:
        if (sample.flags & SAMPLE_FLAG_VALID) {
            snprintf(line, sizeof(line), "%u,%lld,%lu,%.2f,%.2f\n",
                     sample.format_version, (long long)sample.timestamp_ms,
                     (unsigned long)sample.counter, sample.temperature, sample.humidity);
        } else {
            // Campos numéricos vazios (padrão CSV) em vez de texto que corrompe parsers
            snprintf(line, sizeof(line), "%u,%lld,%lu,,\n",
                     sample.format_version, (long long)sample.timestamp_ms,
                     (unsigned long)sample.counter);
        }

        if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
            bool ok = append_line(CSV_FILE_PATH, line);
            xSemaphoreGive(s_spi_mutex);
            mark_write_result(ok);
            if (ok && (sample.flags & SAMPLE_FLAG_VALID)) {
                ESP_LOGI(TAG, "Logged to SD -> Temp: %.2f C | Hum: %.2f %%", sample.temperature, sample.humidity);
            }
        } else {
            ESP_LOGW(TAG, "SPI mutex timeout, sample #%lu lost", (unsigned long)sample.counter);
        }
    }
}

esp_err_t storage_mount_sd(int cs_pin, SemaphoreHandle_t spi_mutex) {
    s_spi_mutex = spi_mutex;

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 4,
        .allocation_unit_size = 16 * 1024
    };
    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = cs_pin;
    slot_config.host_id = SPI2_HOST;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.max_freq_khz = 5000;

    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        system_status_set(SYS_STATUS_SD_ERROR);
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t ret = esp_vfs_fat_sdspi_mount(MOUNT_POINT, &host, &slot_config, &mount_config, &s_card);
    xSemaphoreGive(s_spi_mutex);

    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to mount SD card: %s", esp_err_to_name(ret));
        system_status_set(SYS_STATUS_SD_ERROR);
        return ret;
    }
    ESP_LOGI(TAG, "microSD mounted successfully. Volume: %s", s_card->cid.name);
    return ESP_OK;
}

esp_err_t storage_start_task(QueueHandle_t sample_queue, QueueHandle_t log_queue, SemaphoreHandle_t spi_mutex) {
    s_sample_queue = sample_queue;
    s_log_queue = log_queue;
    s_spi_mutex = spi_mutex;
    return (xTaskCreate(storage_task, "storage_task", 6144, NULL, 5, NULL) == pdPASS) ? ESP_OK : ESP_FAIL;
}
