#ifndef OPLOG_H
#define OPLOG_H

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <stdint.h>

typedef enum {
    OPLOG_LEVEL_INFO,
    OPLOG_LEVEL_WARN,
    OPLOG_LEVEL_ERROR
} oplog_level_t;

typedef enum {
    OPLOG_BOOT_COMPLETED        = 1000,
    OPLOG_SEQ_RESUMED           = 1001,
    OPLOG_HUB_QUEUE_FULL        = 1100,
    OPLOG_SENSOR_RECOVERED      = 2000,
    OPLOG_SENSOR_FAILED         = 2001,
    OPLOG_SD_FULL               = 3000,
    OPLOG_SD_SPACE_RECOVERED    = 3001,
    OPLOG_SD_REMOVED            = 3002,
    OPLOG_SD_BACK               = 3003,
    OPLOG_SD_QUEUE_OPENED       = 3004,
    OPLOG_SD_SEGMENTS_DELETED   = 3005,
    OPLOG_SD_QUEUE_ERROR        = 3006,
    OPLOG_TELEMETRY_CONNECTED   = 4000,
    OPLOG_TELEMETRY_DISCONNECTED= 4001,
    OPLOG_TELEMETRY_BACKLOG_FULL= 4002,
    OPLOG_WIFI_CONNECTED        = 5000,
    OPLOG_WIFI_NO_CREDENTIALS   = 5001,
    OPLOG_WIFI_DISCONNECTED     = 5002,
    OPLOG_CONFIG_CREATED        = 7000,
    OPLOG_CONFIG_INVALID_JSON   = 7001,
    OPLOG_CONFIG_BAD_VERSION    = 7002,
    OPLOG_CONFIG_VALUE_REJECTED = 7003,
    OPLOG_CONFIG_SAVE_FAILED    = 7004,
    OPLOG_TIME_SYNCED           = 8000,
} oplog_code_t;

typedef struct {
    int64_t uptime_ms;
    int64_t utc_ms;            
    oplog_level_t level;
    uint16_t event_code;
    char message[64];
} oplog_entry_t;

/** @brief Define a fila esvaziada pela `storage_task`. */
esp_err_t oplog_init(QueueHandle_t log_queue);

/** @brief se a fila estiver cheia, a entrada é descartada. */
void oplog_log(oplog_level_t level, oplog_code_t code, const char *msg);

#endif