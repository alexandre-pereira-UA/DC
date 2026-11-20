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
#include <stdlib.h>

static const char *TAG = "STORAGE";

#define MIN_FREE_SPACE_MB          5
#define AUDIT_LOG_FORMAT_VERSION   1
#define SD_RETRY_PERIOD_MS         3000   

#define CSV_HEADER    "format_version,timestamp_ms,counter,temp_c,hum_pct\n"
#define AUDIT_HEADER  "format_version,timestamp_ms,level,code,message\n"

static sdmmc_card_t *s_card = NULL;
static int s_cs_pin = -1;
static bool s_card_ok = false;            
static SemaphoreHandle_t s_spi_mutex = NULL;
static QueueHandle_t s_sample_queue = NULL;
static QueueHandle_t s_log_queue = NULL;
static QueueSetHandle_t s_input_set = NULL;
static uint32_t s_free_mb = 1000;
static uint32_t s_lost_samples = 0;
static uint32_t s_lost_log_entries = 0;
static uint32_t s_sample_write_count = 0;
static bool s_sd_full = false;
static char s_line[160];

static esp_err_t mount_card(void);
static void unmount_card(void);
static bool append_line(const char *path, const char *line);
static bool prepare_files(void);
static void on_write_result(bool ok);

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

static void refresh_free_space(void) {
    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
        storage_get_free_space_mb(NULL, &s_free_mb);
        xSemaphoreGive(s_spi_mutex);
    }
}

static void try_remount(void) {
    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) != pdTRUE) return;
    unmount_card();
    esp_err_t err = mount_card();
    bool ok = (err == ESP_OK) && prepare_files();
    if (err == ESP_OK && !ok) unmount_card();
    xSemaphoreGive(s_spi_mutex);

    if (!ok) {
        ESP_LOGW(TAG, "Remount attempt failed: %s", esp_err_to_name(err));
        return;
    }
    s_card_ok = true;
    system_status_clear(SYS_STATUS_SD_ERROR);
    refresh_free_space();
    char msg[64];
    snprintf(msg, sizeof(msg), "SD back, lost: %lu samples, %lu log entries",
             (unsigned long)s_lost_samples, (unsigned long)s_lost_log_entries);
    ESP_LOGI(TAG, "%s", msg);
    oplog_log(OPLOG_LEVEL_INFO, 1005, msg);
    s_lost_samples = 0;
    s_lost_log_entries = 0;
}

static void handle_log_entry(const oplog_entry_t *entry) {
    if (!s_card_ok) {
        s_lost_log_entries++;
        return;
    }
    const char *lvl = (entry->level == OPLOG_LEVEL_INFO) ? "INFO" :
                      (entry->level == OPLOG_LEVEL_WARN) ? "WARN" : "ERROR";
    char msg[sizeof(entry->message)];
    for (size_t i = 0; i < sizeof(msg); i++) {
        char c = entry->message[i];
        msg[i] = (c == '"' || c == '\n' || c == '\r') ? ' ' : c;
    }
    msg[sizeof(msg) - 1] = '\0';
    snprintf(s_line, sizeof(s_line), "%d,%lld,%s,%u,\"%s\"\n", AUDIT_LOG_FORMAT_VERSION,
             (long long)entry->timestamp_ms, lvl, (unsigned)entry->event_code, msg);

    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
        bool ok = append_line(LOG_FILE_PATH, s_line);
        xSemaphoreGive(s_spi_mutex);
        on_write_result(ok);
    } else {
        s_lost_log_entries++;
        ESP_LOGW(TAG, "SPI mutex timeout, audit entry %u lost", (unsigned)entry->event_code);
    }
}

static void handle_sample(const sensor_sample_t *sample) {
    if (!s_card_ok) {
        s_lost_samples++;
        return;
    }
    if ((++s_sample_write_count % 30) == 0) {
        refresh_free_space();
    }
    if (s_free_mb < MIN_FREE_SPACE_MB) {
        if (!s_sd_full) {
            s_sd_full = true;
            system_status_set(SYS_STATUS_SD_FULL);
            oplog_log(OPLOG_LEVEL_ERROR, 1001, "SD full: CSV logging suspended");
        }
        s_lost_samples++;
        return;
    }
    if (s_sd_full) {
        s_sd_full = false;
        system_status_clear(SYS_STATUS_SD_FULL);
        oplog_log(OPLOG_LEVEL_INFO, 1003, "SD space recovered: CSV logging resumed");
    }

    if (sample->flags & SAMPLE_FLAG_VALID) {
        snprintf(s_line, sizeof(s_line), "%u,%lld,%lu,%.2f,%.2f\n", sample->format_version,
                 (long long)sample->timestamp_ms, (unsigned long)sample->counter,
                 sample->temperature, sample->humidity);
        ESP_LOGI(TAG, "Sample #%lu: Temp=%.2f C | Hum=%.2f %%",
                     (unsigned long)sample->counter, sample->temperature, sample->humidity);
    } else {
        snprintf(s_line, sizeof(s_line), "%u,%lld,%lu,,\n", sample->format_version,
                 (long long)sample->timestamp_ms, (unsigned long)sample->counter);
        ESP_LOGI(TAG, "Sample #%lu: Temp=%.2f C | Hum=%.2f %%",
                     (unsigned long)sample->counter, sample->temperature, sample->humidity);
    }

    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
        bool ok = append_line(CSV_FILE_PATH, s_line);
        xSemaphoreGive(s_spi_mutex);
        on_write_result(ok);
        if (!ok) s_lost_samples++;
    } else {
        s_lost_samples++;
        ESP_LOGW(TAG, "SPI mutex timeout, sample #%lu lost", (unsigned long)sample->counter);
    }
}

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
        esp_vfs_fat_sdcard_unmount(MOUNT_POINT, s_card);   
        s_card = NULL;
    }
}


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


static void card_lost(const char *why) {
    if (s_card_ok) {
        ESP_LOGE(TAG, "microSD lost (%s)", why);
        oplog_log(OPLOG_LEVEL_ERROR, 1004, "SD card removed or not responding");
    }
    s_card_ok = false;
    system_status_set(SYS_STATUS_SD_ERROR);        
}


static esp_err_t probe_card(void) {
    static uint8_t sector[512] __attribute__((aligned(4)));
    if (s_card == NULL) return ESP_ERR_INVALID_STATE;
    return sdmmc_read_sectors(s_card, sector, 0, 1);
}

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

static void on_write_result(bool ok) {
    if (!ok) {
        card_lost("write failed");
    }
}


static void storage_task(void *pvParameters) {
    (void)pvParameters;
    if (s_card != NULL && xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) == pdTRUE) {
        s_card_ok = prepare_files();
        xSemaphoreGive(s_spi_mutex);
    }
    if (s_card_ok) {
        system_status_clear(SYS_STATUS_SD_ERROR);
        refresh_free_space();
    } else {
        system_status_set(SYS_STATUS_SD_ERROR);
    }

    TickType_t next_retry = xTaskGetTickCount() + pdMS_TO_TICKS(SD_RETRY_PERIOD_MS);

    for (;;) {
        /* Card present: sleep until there is work. Card missing: also wake to retry. */
        TickType_t timeout = portMAX_DELAY;
        if (!s_card_ok) {
            int32_t remaining = (int32_t)(next_retry - xTaskGetTickCount());
            timeout = (remaining > 0) ? (TickType_t)remaining : 0;
        }

        QueueSetMemberHandle_t ready = xQueueSelectFromSet(s_input_set, timeout);
        if (ready == s_log_queue) {
            oplog_entry_t entry;
            if (xQueueReceive(s_log_queue, &entry, 0) == pdTRUE) handle_log_entry(&entry);
        } else if (ready == s_sample_queue) {
            sensor_sample_t sample;
            if (xQueueReceive(s_sample_queue, &sample, 0) == pdTRUE) handle_sample(&sample);
            
        }

        if (!s_card_ok && (int32_t)(xTaskGetTickCount() - next_retry) >= 0) {
            try_remount();
            next_retry = xTaskGetTickCount() + pdMS_TO_TICKS(SD_RETRY_PERIOD_MS);
        }
    }
}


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
    if (!sample_queue || !log_queue || !spi_mutex) return ESP_ERR_INVALID_ARG;
    s_sample_queue = sample_queue;
    s_log_queue = log_queue;
    s_spi_mutex = spi_mutex;

    UBaseType_t log_len = uxQueueMessagesWaiting(log_queue) + uxQueueSpacesAvailable(log_queue);
    s_input_set = xQueueCreateSet(uxQueueSpacesAvailable(sample_queue) + log_len);
    if (s_input_set == NULL) return ESP_ERR_NO_MEM;

    /* A queue must be empty to join a set: park log entries posted during boot, then re-send them */
    UBaseType_t parked = uxQueueMessagesWaiting(log_queue);
    oplog_entry_t *boot_entries = parked ? malloc(parked * sizeof(oplog_entry_t)) : NULL;
    if (parked && !boot_entries) return ESP_ERR_NO_MEM;
    for (UBaseType_t n = 0; n < parked; n++) xQueueReceive(log_queue, &boot_entries[n], 0);

    bool joined = (xQueueAddToSet(sample_queue, s_input_set) == pdPASS) &&
                  (xQueueAddToSet(log_queue, s_input_set) == pdPASS);

    for (UBaseType_t n = 0; n < parked; n++) xQueueSend(log_queue, &boot_entries[n], 0);
    free(boot_entries);
    if (!joined) return ESP_FAIL;

    return (xTaskCreate(storage_task, "storage_task", 6144, NULL, 5, NULL) == pdPASS) ? ESP_OK : ESP_FAIL;
}