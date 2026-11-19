#include "oplog.h"
#include "esp_timer.h"
#include <string.h>
#include <stdio.h>

static QueueHandle_t s_log_queue = NULL;

esp_err_t oplog_init(QueueHandle_t log_queue) {
    if (log_queue == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    s_log_queue = log_queue;
    return ESP_OK;
}

void oplog_log(oplog_level_t level, uint16_t code, const char *msg) {
    if (s_log_queue == NULL || msg == NULL) {
        return;
    }

    oplog_entry_t entry;
    entry.timestamp_ms = esp_timer_get_time() / 1000;
    entry.level = level;
    entry.event_code = code;
    strncpy(entry.message, msg, sizeof(entry.message) - 1);
    entry.message[sizeof(entry.message) - 1] = '\0';

    xQueueSend(s_log_queue, &entry, 0);
}