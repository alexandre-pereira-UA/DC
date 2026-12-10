#include "oplog.h"
#include "system_status.h"
#include "esp_timer.h"
#include <string.h>
#include <sys/time.h>

static QueueHandle_t s_log_queue = NULL;

static SemaphoreHandle_t s_recent_mutex = NULL;
static oplog_entry_t s_recent[OPLOG_RECENT_CAPACITY];
static size_t s_recent_head = 0;         
static size_t s_recent_count = 0;
static SemaphoreHandle_t s_listener = NULL;

// Prepara a fila onde os registos serão enviados.
esp_err_t oplog_init(QueueHandle_t log_queue) {
    if (log_queue == NULL) return ESP_ERR_INVALID_ARG;
    s_log_queue = log_queue;
    s_recent_mutex = xSemaphoreCreateMutex();
    return (s_recent_mutex != NULL) ? ESP_OK : ESP_ERR_NO_MEM;
}

// Cria um registo e guarda-o na fila e na lista recente.
void oplog_log(oplog_level_t level, oplog_code_t code, const char *msg) {
    if (s_log_queue == NULL || msg == NULL) return;

    oplog_entry_t entry = {
        .uptime_ms = esp_timer_get_time() / 1000,
        .utc_ms = 0,
        .level = level,
        .event_code = (uint16_t)code,
    };
    if (system_status_get() & SYS_STATUS_TIME_SYNCED) {
        struct timeval now;
        gettimeofday(&now, NULL);
        entry.utc_ms = (int64_t)now.tv_sec * 1000 + now.tv_usec / 1000;
    }
    strncpy(entry.message, msg, sizeof(entry.message) - 1);
    entry.message[sizeof(entry.message) - 1] = '\0';

    xQueueSend(s_log_queue, &entry, 0);

    if (s_recent_mutex && xSemaphoreTake(s_recent_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        s_recent[s_recent_head] = entry;
        s_recent_head = (s_recent_head + 1) % OPLOG_RECENT_CAPACITY;
        if (s_recent_count < OPLOG_RECENT_CAPACITY) s_recent_count++;
        xSemaphoreGive(s_recent_mutex);
    }
    if (s_listener) {
        xSemaphoreGive(s_listener);
    }
}

// Copia para o destino os registos mais recentes guardados na RAM.
size_t oplog_get_recent(oplog_entry_t *out, size_t max) {
    if (out == NULL || s_recent_mutex == NULL) return 0;
    if (xSemaphoreTake(s_recent_mutex, pdMS_TO_TICKS(50)) != pdTRUE) return 0;
    size_t n = (s_recent_count < max) ? s_recent_count : max;
    for (size_t i = 0; i < n; i++) {
        out[i] = s_recent[(s_recent_head + OPLOG_RECENT_CAPACITY - n + i) % OPLOG_RECENT_CAPACITY];
    }
    xSemaphoreGive(s_recent_mutex);
    return n;
}

// Define o semáforo avisado quando chega um novo registo.
void oplog_set_listener(SemaphoreHandle_t semaphore) {
    s_listener = semaphore;
}