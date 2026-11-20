#include "oplog.h"
#include "system_status.h"
#include "esp_timer.h"
#include <string.h>
#include <sys/time.h>

static QueueHandle_t s_log_queue = NULL;

esp_err_t oplog_init(QueueHandle_t log_queue) {
    if (log_queue == NULL) return ESP_ERR_INVALID_ARG;
    s_log_queue = log_queue;
    return ESP_OK;
}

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
}