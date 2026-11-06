#include "storage.h"
#include "sample_data.h"
#include "oplog.h"
#include "system_status.h"
#include "esp_vfs_fat.h"
#include "driver/sdspi_host.h"
#include "sdmmc_cmd.h"
#include "esp_log.h"
#include <sys/stat.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

static const char *TAG = "STORAGE";

#define MIN_FREE_SPACE_MB          5
#define AUDIT_LOG_FORMAT_VERSION   1
#define SD_PROBE_PERIOD_MS         1000   /* card present: probe every second */
#define SD_RETRY_PERIOD_MS         3000   /* card absent: remount attempts (each holds the SPI mutex) */

#define CSV_HEADER    "format_version,timestamp_ms,counter,temp_c,hum_pct\n"
#define AUDIT_HEADER  "format_version,timestamp_ms,level,code,message\n"

static sdmmc_card_t *s_card = NULL;
static int s_cs_pin = -1;
static bool s_card_ok = false;            /* written only by storage_task once it is running */
static SemaphoreHandle_t s_spi_mutex = NULL;
static QueueHandle_t s_sample_queue = NULL;
static QueueHandle_t s_log_queue = NULL;

esp_err_t storage_get_free_space_mb(uint32_t *total_mb, uint32_t *free_mb) {
    uint64_t total_bytes = 0;
    uint64_t free_bytes = 0;
    esp_err_t ret = esp_vfs_fat_info(MOUNT_POINT, &total_bytes, &free_bytes);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "esp_vfs_fat_info failed: %s", esp_err_to_name(ret));
        return ret;
    }
    if (total_mb) *total_mb = (uint32_t)(total_bytes / (1024 * 1024));
    if (free_mb)  *free_mb  = (uint32_t)(free_bytes / (1024 * 1024));
    return ESP_OK;
}

/* ---------- mount / unmount (call with the SPI mutex held) ---------- */

static esp_err_t mount_card(void) {
    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 4,
        .allocation_unit_size = 16 * 1024
    };
    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = s_cs_pin;
    slot_config.host_id = SPI2_HOST;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.max_freq_khz = 5000;

    esp_err_t ret = esp_vfs_fat_sdspi_mount(MOUNT_POINT, &host, &slot_config, &mount_config, &s_card);
    if (ret != ESP_OK) {
        s_card = NULL;
    }
    return ret;
}

static void unmount_card(void) {
    if (s_card != NULL) {
        esp_vfs_fat_sdcard_unmount(MOUNT_POINT, s_card);   /* frees s_card, keeps the SPI bus */
        s_card = NULL;
    }
}

/* ---------- file helpers ---------- */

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

static bool prepare_files(void) {
    bool ok = ensure_file_with_header(CSV_FILE_PATH, CSV_HEADER);
    ok = ensure_file_with_header(LOG_FILE_PATH, AUDIT_HEADER) && ok;
    return ok;
}

/* ---------- card supervision ---------- */

static void card_lost(const char *why) {
    if (s_card_ok) {
        ESP_LOGE(TAG, "microSD lost (%s)", why);
        oplog_log(OPLOG_LEVEL_ERROR, 1004, "SD card removed or not responding");
    }
    s_card_ok = false;
    system_status_set(SYS_STATUS_SD_ERROR);        /* red LED + "SD:ERR" on the TFT */
}

/* Reads sector 0 straight from the card (bypasses the FatFs cache) */
/* Reads sector 0 straight from the card (bypasses the FatFs cache) */
static esp_err_t probe_card(void) {
    static uint8_t sector[512] __attribute__((aligned(4)));
    if (s_card == NULL) return ESP_ERR_INVALID_STATE;
    return sdmmc_read_sectors(s_card, sector, 0, 1);
}

/* Returns true only in the cycle in which the card has just been recovered. */
static bool sd_supervise(uint32_t *lost_samples) {
    bool recovered = false;

    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) != pdTRUE) {
        return false;
    }

    if (s_card_ok) {
        esp_err_t st = probe_card();
        if (st != ESP_OK) {
            ESP_LOGW(TAG, "Probe failed: %s", esp_err_to_name(st));
            card_lost("probe failed");
        }
    } else {
        unmount_card();
        esp_err_t err = mount_card();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Remount attempt failed: %s (0x%x)", esp_err_to_name(err), (unsigned)err);
        } else if (!prepare_files()) {
            ESP_LOGW(TAG, "Card mounted but files not usable");
            unmount_card();
        } else {
            s_card_ok = true;
            recovered = true;
            system_status_clear(SYS_STATUS_SD_ERROR);
            char msg[64];
            snprintf(msg, sizeof(msg), "SD card back, samples not stored: %lu",
                     (unsigned long)*lost_samples);
            ESP_LOGI(TAG, "%s", msg);
            oplog_log(OPLOG_LEVEL_INFO, 1005, msg);
            *lost_samples = 0;
        }
    }

    xSemaphoreGive(s_spi_mutex);
    return recovered;
}

/* A failed write means the card is gone (or broken): flag it right away */
static void on_write_result(bool ok) {
    if (!ok) {
        card_lost("write failed");
    }
}

/* ---------- task ---------- */

static void storage_task(void *pvParameters) {
    sensor_sample_t sample;
    oplog_entry_t log_entry;
    uint32_t free_mb = 1000;
    uint32_t total_mb = 0;
    uint32_t sample_write_count = 0;
    uint32_t lost_samples = 0;
    bool sd_full = false;
    char line[160];
    ESP_LOGI(TAG, "storage_task: SD hot-plug supervision enabled");

    /* Initial state: card mounted by storage_mount_sd(), or absent */
    if (s_card != NULL && xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) == pdTRUE) {
        s_card_ok = prepare_files();
        if (s_card_ok) {
            system_status_clear(SYS_STATUS_SD_ERROR);
            if (storage_get_free_space_mb(&total_mb, &free_mb) == ESP_OK) {
                ESP_LOGI(TAG, "microSD Ready: Total=%lu MB, Free=%lu MB",
                         (unsigned long)total_mb, (unsigned long)free_mb);
            } else {
                free_mb = 1000;
            }
        } else {
            system_status_set(SYS_STATUS_SD_ERROR);
        }
        xSemaphoreGive(s_spi_mutex);
    } else {
        system_status_set(SYS_STATUS_SD_ERROR);
    }

    TickType_t next_check = xTaskGetTickCount() +
                            pdMS_TO_TICKS(s_card_ok ? SD_PROBE_PERIOD_MS : SD_RETRY_PERIOD_MS);

    for (;;) {
        /* 0. Supervise the card: detect removal, remount after reinsertion */
        if ((int32_t)(xTaskGetTickCount() - next_check) >= 0) {
            if (sd_supervise(&lost_samples)) {
                if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
                    storage_get_free_space_mb(NULL, &free_mb);
                    xSemaphoreGive(s_spi_mutex);
                }
            }
            next_check = xTaskGetTickCount() +
                         pdMS_TO_TICKS(s_card_ok ? SD_PROBE_PERIOD_MS : SD_RETRY_PERIOD_MS);
        }

        /* 1. Audit entries: only drained while the card is usable (they wait in the queue otherwise) */
        while (s_card_ok && xQueueReceive(s_log_queue, &log_entry, 0) == pdTRUE) {
            const char *lvl = (log_entry.level == OPLOG_LEVEL_INFO) ? "INFO" :
                              (log_entry.level == OPLOG_LEVEL_WARN) ? "WARN" : "ERROR";
            char msg[sizeof(log_entry.message)];
            for (size_t i = 0; i < sizeof(msg); i++) {
                char c = log_entry.message[i];
                msg[i] = (c == '"' || c == '\n' || c == '\r') ? ' ' : c;
            }
            msg[sizeof(msg) - 1] = '\0';

            snprintf(line, sizeof(line), "%d,%lld,%s,%u,\"%s\"\n",
                     AUDIT_LOG_FORMAT_VERSION, (long long)log_entry.timestamp_ms,
                     lvl, (unsigned)log_entry.event_code, msg);

            if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
                bool ok = append_line(LOG_FILE_PATH, line);
                xSemaphoreGive(s_spi_mutex);
                on_write_result(ok);
            } else {
                ESP_LOGW(TAG, "SPI mutex timeout, audit entry %u lost", (unsigned)log_entry.event_code);
            }
        }

        /* 2. Samples */
        if (xQueueReceive(s_sample_queue, &sample, pdMS_TO_TICKS(100)) != pdTRUE) {
            continue;
        }

        if (!s_card_ok) {
            lost_samples++;                /* no card: count the sample, do not block anyone */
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

        if (sample.flags & SAMPLE_FLAG_VALID) {
            snprintf(line, sizeof(line), "%u,%lld,%lu,%.2f,%.2f\n",
                     sample.format_version, (long long)sample.timestamp_ms,
                     (unsigned long)sample.counter, sample.temperature, sample.humidity);
        } else {
            snprintf(line, sizeof(line), "%u,%lld,%lu,,\n",
                     sample.format_version, (long long)sample.timestamp_ms,
                     (unsigned long)sample.counter);
        }

        if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
            bool ok = append_line(CSV_FILE_PATH, line);
            xSemaphoreGive(s_spi_mutex);
            on_write_result(ok);
            if (ok && (sample.flags & SAMPLE_FLAG_VALID)) {
                ESP_LOGI(TAG, "Logged to SD -> Temp: %.2f C | Hum: %.2f %%",
                         sample.temperature, sample.humidity);
            } else if (!ok) {
                lost_samples++;
            }
        } else {
            ESP_LOGW(TAG, "SPI mutex timeout, sample #%lu lost", (unsigned long)sample.counter);
        }
    }
}

/* ---------- public API ---------- */

esp_err_t storage_mount_sd(int cs_pin, SemaphoreHandle_t spi_mutex) {
    s_spi_mutex = spi_mutex;
    s_cs_pin = cs_pin;

    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        system_status_set(SYS_STATUS_SD_ERROR);
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t ret = mount_card();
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