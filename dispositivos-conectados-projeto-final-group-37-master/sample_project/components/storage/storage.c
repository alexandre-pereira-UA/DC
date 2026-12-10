#include "storage.h"
#include "storage_queue.h"
#include "oplog.h"
#include "system_status.h"
#include "esp_vfs_fat.h"
#include "driver/sdspi_host.h"
#include "sdmmc_cmd.h"
#include "esp_log.h"
#include "config.h"
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>

static const char *TAG = "STORAGE";

#define MIN_FREE_SPACE_MB          5
#define FREE_SPACE_CHECK_EVERY     30      
#define AUDIT_LOG_FORMAT_VERSION   2       
#define SD_RETRY_PERIOD_MS         3000 
#define SD_HEALTH_CHECK_MS         10000   

#define AUDIT_HEADER    "format_version,uptime_ms,utc_ms,level,code,message\n"
#define AUDIT_OLD_PATH  "/sdcard/audit_v1.log"

static sdmmc_card_t *s_card = NULL;
static int s_cs_pin = -1;
static volatile bool s_card_ok = false;
static SemaphoreHandle_t s_spi_mutex = NULL;
static QueueHandle_t s_sample_queue = NULL;
static QueueHandle_t s_log_queue = NULL;
static QueueSetHandle_t s_input_set = NULL;      
static TaskHandle_t s_pending_listener = NULL;  


static uint32_t s_free_mb = 1000;
static uint32_t s_lost_samples = 0;
static uint32_t s_lost_log_entries = 0;
static uint32_t s_sample_write_count = 0;
static bool s_sd_full = false;
static char s_line[192];

static void publish_pending(void);

// Devolve o espaço total e livre no cartão, em MB.
esp_err_t storage_get_free_space_mb(uint32_t *total_mb, uint32_t *free_mb) {
    uint64_t total_bytes = 0, free_bytes = 0;
    esp_err_t ret = esp_vfs_fat_info(MOUNT_POINT, &total_bytes, &free_bytes);
    if (ret != ESP_OK) return ret;
    if (total_mb) *total_mb = (uint32_t)(total_bytes / (1024 * 1024));
    if (free_mb)  *free_mb  = (uint32_t)(free_bytes / (1024 * 1024));
    return ESP_OK;
}

// Liga o cartão microSD ao sistema de ficheiros.
static esp_err_t mount_card(void) {
    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 4,
        .allocation_unit_size = 16 * 1024,
    };
    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = s_cs_pin;
    slot_config.host_id = SPI2_HOST;
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.max_freq_khz = 5000;
    esp_err_t ret = esp_vfs_fat_sdspi_mount(MOUNT_POINT, &host, &slot_config, &mount_config, &s_card);
    if (ret != ESP_OK) s_card = NULL;
    return ret;
}

// Desliga o cartão microSD do sistema de ficheiros.
static void unmount_card(void) {
    if (s_card != NULL) {
        esp_vfs_fat_sdcard_unmount(MOUNT_POINT, s_card);
        s_card = NULL;
    }
}

// Acrescenta uma linha ao fim de um ficheiro.
static bool append_line(const char *path, const char *line) {
    FILE *f = fopen(path, "a");
    if (f == NULL) return false;
    bool ok = (fputs(line, f) >= 0);
    if (fclose(f) != 0) ok = false;
    return ok;
}

// Cria o ficheiro de registo ou atualiza o seu cabeçalho.
static bool ensure_audit_log(void) {
    FILE *f = fopen(LOG_FILE_PATH, "r");
    if (f) {
        char first[96] = {0};
        bool same = fgets(first, sizeof(first), f) && strcmp(first, AUDIT_HEADER) == 0;
        fclose(f);
        if (same) return true;
        unlink(AUDIT_OLD_PATH);
        rename(LOG_FILE_PATH, AUDIT_OLD_PATH);
    }
    f = fopen(LOG_FILE_PATH, "w");
    if (!f) return false;
    bool ok = fputs(AUDIT_HEADER, f) >= 0;
    return (fclose(f) == 0) && ok;
}

// Prepara os ficheiros e a fila guardada no cartão.
static bool prepare_card(void) {
    if (!ensure_audit_log()) return false;
    if (squeue_open() != ESP_OK) {
        ESP_LOGE(TAG, "Persistent queue could not be opened");
        return false;
    }
    publish_pending();                  
    return true;
}

// Marca o cartão como indisponível e atualiza o estado do sistema.
static void card_lost(void) {
    if (s_card_ok) {
        ESP_LOGE(TAG, "microSD lost");
        oplog_log(OPLOG_LEVEL_ERROR, OPLOG_SD_REMOVED, "SD card removed or not responding");
    }
    s_card_ok = false;
    squeue_close();
    system_status_set(SYS_STATUS_SD_ERROR);
}

// Atualiza a quantidade de espaço livre no cartão.
static void refresh_free_space(void) {
    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
        storage_get_free_space_mb(NULL, &s_free_mb);
        xSemaphoreGive(s_spi_mutex);
    }
}

// Regista quantos itens estão à espera na fila guardada.
static void log_queue_state(void) {
    char msg[64];
    snprintf(msg, sizeof(msg), "Queue open: %lu pending", (unsigned long)squeue_pending());
    oplog_log(OPLOG_LEVEL_INFO, OPLOG_SD_QUEUE_OPENED, msg);
}

// Avisa a tarefa à espera quando há itens por enviar.
static void notify_if_pending(void) {
    if (s_pending_listener && squeue_pending() > 0) {
        xTaskNotifyGive(s_pending_listener);      
    }
}

// Atualiza no estado do sistema o número de itens por enviar.
static void publish_pending(void) {
    system_status_set_pending(squeue_pending());
}

// Tenta ligar novamente o cartão e preparar os ficheiros.
static void try_remount(void) {
    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) != pdTRUE) return;
    unmount_card();
    esp_err_t err = mount_card();
    bool ok = (err == ESP_OK) && prepare_card();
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
    snprintf(msg, sizeof(msg), "SD back, dropped: %lu samples, %lu log entries",
             (unsigned long)s_lost_samples, (unsigned long)s_lost_log_entries);
    oplog_log(OPLOG_LEVEL_INFO, OPLOG_SD_BACK, msg);
    log_queue_state();
    s_lost_samples = 0;
    s_lost_log_entries = 0;
    config_sd_available(s_spi_mutex);
}

// Verifica se o cartão continua a responder.
static void check_card(void) {
    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) != pdTRUE) return;   
    esp_err_t err = sdmmc_get_status(s_card);
    xSemaphoreGive(s_spi_mutex);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Health check: microSD not responding (%s)", esp_err_to_name(err));
        card_lost();
    }
}

// Guarda uma entrada do registo no ficheiro de auditoria.
static void handle_log_entry(const oplog_entry_t *entry) {
    if (!s_card_ok) { s_lost_log_entries++; return; }

    const char *lvl = (entry->level == OPLOG_LEVEL_INFO) ? "INFO" :
                      (entry->level == OPLOG_LEVEL_WARN) ? "WARN" : "ERROR";
    char msg[sizeof(entry->message)];
    for (size_t i = 0; i < sizeof(msg); i++) {
        char c = entry->message[i];
        msg[i] = (c == '"' || c == '\n' || c == '\r') ? ' ' : c;
    }
    msg[sizeof(msg) - 1] = '\0';
    snprintf(s_line, sizeof(s_line), "%d,%lld,%lld,%s,%u,\"%s\"\n", AUDIT_LOG_FORMAT_VERSION,
             (long long)entry->uptime_ms, (long long)entry->utc_ms, lvl,
             (unsigned)entry->event_code, msg);

    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
        bool ok = append_line(LOG_FILE_PATH, s_line);
        xSemaphoreGive(s_spi_mutex);
        if (!ok) card_lost();
    } else {
        s_lost_log_entries++;
    }
}

// Apaga registos já enviados se faltar espaço no cartão.
static bool ensure_free_space(void) {
    if (s_free_mb >= MIN_FREE_SPACE_MB) return true;
    size_t deleted = 0;
    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
        squeue_delete_acked_segments(&deleted);
        storage_get_free_space_mb(NULL, &s_free_mb);
        xSemaphoreGive(s_spi_mutex);
    }
    if (deleted > 0) {
        char msg[64];
        snprintf(msg, sizeof(msg), "Deleted %u delivered segments", (unsigned)deleted);
        oplog_log(OPLOG_LEVEL_WARN, OPLOG_SD_SEGMENTS_DELETED, msg);
    }
    return s_free_mb >= MIN_FREE_SPACE_MB;
}

// Guarda uma medição na fila do cartão, se houver espaço.
static void handle_sample(const sensor_sample_t *sample) {
    if (!s_card_ok) { s_lost_samples++; return; }

    if ((++s_sample_write_count % FREE_SPACE_CHECK_EVERY) == 0) refresh_free_space();
    if (!ensure_free_space()) {
        if (!s_sd_full) {
            s_sd_full = true;
            system_status_set(SYS_STATUS_SD_FULL);
            oplog_log(OPLOG_LEVEL_ERROR, OPLOG_SD_FULL, "SD full of undelivered records");
        }
        s_lost_samples++;
        return;
    }
    if (s_sd_full) {
        s_sd_full = false;
        system_status_clear(SYS_STATUS_SD_FULL);
        oplog_log(OPLOG_LEVEL_INFO, OPLOG_SD_SPACE_RECOVERED, "SD space recovered");
    }

    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) != pdTRUE) {
        s_lost_samples++;
        ESP_LOGW(TAG, "SPI mutex timeout, seq %lu dropped", (unsigned long)sample->seq);
        return;
    }
    esp_err_t err = squeue_append(sample);
    xSemaphoreGive(s_spi_mutex);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Stored seq %lu (%lu pending)", (unsigned long)sample->seq,
            (unsigned long)squeue_pending());
        publish_pending();
        if (s_pending_listener) xTaskNotifyGive(s_pending_listener);   
    } else {
        s_lost_samples++;
        card_lost();
    }
}

// Prepara o cartão e trata medições, registos e falhas.
static void storage_task(void *pvParameters) {
    (void)pvParameters;

    if (s_card != NULL && xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) == pdTRUE) {
        s_card_ok = prepare_card();
        xSemaphoreGive(s_spi_mutex);
    }
    if (s_card_ok) {
        system_status_clear(SYS_STATUS_SD_ERROR);
        refresh_free_space();
        ESP_LOGI(TAG, "microSD ready: %lu MB free", (unsigned long)s_free_mb);
        log_queue_state();
        notify_if_pending();              
    } else {
        system_status_set(SYS_STATUS_SD_ERROR);
    }

    TickType_t next_retry = xTaskGetTickCount() + pdMS_TO_TICKS(SD_RETRY_PERIOD_MS);
    TickType_t next_check = xTaskGetTickCount() + pdMS_TO_TICKS(SD_HEALTH_CHECK_MS);

    for (;;) {
        int32_t remaining = (int32_t)((s_card_ok ? next_check : next_retry) - xTaskGetTickCount());
        TickType_t timeout = (remaining > 0) ? (TickType_t)remaining : 0;

        QueueSetMemberHandle_t ready = xQueueSelectFromSet(s_input_set, timeout);
        if (ready == s_log_queue) {
            oplog_entry_t entry;
            if (xQueueReceive(s_log_queue, &entry, 0) == pdTRUE) handle_log_entry(&entry);
        } else if (ready == s_sample_queue) {
            sensor_sample_t sample;
            if (xQueueReceive(s_sample_queue, &sample, 0) == pdTRUE) handle_sample(&sample);
        }

        TickType_t now = xTaskGetTickCount();
        if (s_card_ok && (int32_t)(now - next_check) >= 0) {
            check_card();
            next_check = now + pdMS_TO_TICKS(SD_HEALTH_CHECK_MS);
            if (!s_card_ok) next_retry = now + pdMS_TO_TICKS(SD_RETRY_PERIOD_MS);
        }
        if (!s_card_ok && (int32_t)(now - next_retry) >= 0) {
            try_remount();
            if (s_card_ok) {
                notify_if_pending();
                next_check = xTaskGetTickCount() + pdMS_TO_TICKS(SD_HEALTH_CHECK_MS);
            }
            next_retry = xTaskGetTickCount() + pdMS_TO_TICKS(SD_RETRY_PERIOD_MS);
        }
    }
}

// Liga o cartão microSD usando o pino e o bloqueio SPI indicados.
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
    ESP_LOGI(TAG, "microSD mounted. Volume: %s", s_card->cid.name);
    return ESP_OK;
}

// Liga as filas à tarefa que guarda os dados no cartão.
esp_err_t storage_start_task(QueueHandle_t sample_queue, QueueHandle_t log_queue, SemaphoreHandle_t spi_mutex) {
    if (!sample_queue || !log_queue || !spi_mutex) return ESP_ERR_INVALID_ARG;
    s_sample_queue = sample_queue;
    s_log_queue = log_queue;
    s_spi_mutex = spi_mutex;

    UBaseType_t log_len = uxQueueMessagesWaiting(log_queue) + uxQueueSpacesAvailable(log_queue);
    s_input_set = xQueueCreateSet(uxQueueSpacesAvailable(sample_queue) + log_len);
    if (s_input_set == NULL) return ESP_ERR_NO_MEM;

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

// Define a tarefa que será avisada quando houver itens por enviar.
esp_err_t storage_set_pending_listener(TaskHandle_t task) {
    s_pending_listener = task;
    return ESP_OK;
}

// Copia medições ainda não enviadas sem as apagar da fila.
esp_err_t storage_peek_pending(sensor_sample_t *out, size_t max, size_t *count) {
    if (!out || !count) return ESP_ERR_INVALID_ARG;
    *count = 0;
    if (!s_card_ok) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) != pdTRUE) return ESP_ERR_TIMEOUT;
    esp_err_t err = squeue_peek(out, max, count);
    xSemaphoreGive(s_spi_mutex);
    return err;
}

// Marca como enviados os registos até ao número indicado.
esp_err_t storage_ack_up_to(uint32_t seq) {
    if (!s_card_ok) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(500)) != pdTRUE) return ESP_ERR_TIMEOUT;
    size_t acked = 0;
    esp_err_t err = squeue_ack_up_to(seq, &acked);
    xSemaphoreGive(s_spi_mutex);
    if (err == ESP_OK && acked > 0) {
        publish_pending();              
    }
    return err;
}

// Devolve quantas medições ainda estão por enviar.
uint32_t storage_get_pending_count(void) {
    return squeue_pending();
}