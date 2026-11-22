#include "telemetry.h"
#include "sample_data.h"
#include "system_status.h"
#include "config.h"
#include "oplog.h"

#include "mqtt_client.h"
#include "cJSON.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <time.h>

static const char *TAG = "TELEMETRY";

#define STORE_FORWARD_CAPACITY  30   /* RAM backlog: replaced by the SD queue in RF17 */

static esp_mqtt_client_handle_t s_mqtt_client = NULL;
static sensor_sample_t s_ring[STORE_FORWARD_CAPACITY];
static size_t s_head = 0;
static size_t s_count = 0;
static uint32_t s_dropped = 0;
static volatile bool s_broker_connected = false;
static bool s_mqtt_started = false;
static QueueHandle_t s_sample_queue = NULL;

static void ring_push(const sensor_sample_t *s) {
    if (s_count == STORE_FORWARD_CAPACITY) {
        s_head = (s_head + 1) % STORE_FORWARD_CAPACITY;
        s_count--;
        if (++s_dropped == 1 || (s_dropped % 100) == 0) {
            /* CHANGED: 3002 -> named code */
            oplog_log(OPLOG_LEVEL_WARN, OPLOG_TELEMETRY_BACKLOG_FULL, "Telemetry backlog full, oldest dropped");
        }
    }
    s_ring[(s_head + s_count) % STORE_FORWARD_CAPACITY] = *s;
    s_count++;
}

/* UTC in ISO 8601 with milliseconds, e.g. "2026-11-22T17:56:17.518Z" (24 chars).
 * Same format as the "utc" column of the SD queue segments (ADR 0013). */
static void utc_to_iso(int64_t utc_ms, char out[25]) {
    time_t secs = (time_t)(utc_ms / 1000);
    struct tm tm;
    gmtime_r(&secs, &tm);
    /* unsigned modulo bounds every field, so -Werror=format-truncation is satisfied */
    snprintf(out, 25, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
             (unsigned)(tm.tm_year + 1900) % 10000u, (unsigned)(tm.tm_mon + 1) % 100u,
             (unsigned)tm.tm_mday % 100u, (unsigned)tm.tm_hour % 100u, (unsigned)tm.tm_min % 100u,
             (unsigned)tm.tm_sec % 100u, (unsigned)(utc_ms % 1000) % 1000u);
}

static char *build_telemetry_payload(const sensor_sample_t *sample) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;

    /* Now 2: tells the server the message layout changed */
    cJSON_AddNumberToObject(root, "format_version", sample->format_version);
    cJSON_AddNumberToObject(root, "node_id", config_get_node_id());

    /* CHANGED: "counter" -> "seq". Monotonic across reboots: the server uses it to spot
     * duplicates and gaps once records are re-sent from the SD queue (RF17). */
    cJSON_AddNumberToObject(root, "seq", sample->seq);

    /* CHANGED: "timestamp_ms" -> "uptime_ms" (same meaning: ms since boot) */
    cJSON_AddNumberToObject(root, "uptime_ms", (double)sample->uptime_ms);

    /* NEW: UTC only when the clock was synchronised by SNTP (RF4').
     * Omitted otherwise, so a 0 is never mistaken for 1970-01-01.
     * cJSON stores numbers as double: ms since 1970 (~1.8e12) is far below 2^53,
     * so the value is exact and is printed as an integer. */
    if (sample->flags & SAMPLE_FLAG_TIME_VALID) {
        cJSON_AddNumberToObject(root, "utc_ms", (double)sample->utc_ms);

        /* NEW: same instant, human-readable (RF4'): the program uses utc_ms, a person reads utc */
        char utc_iso[25];
        utc_to_iso(sample->utc_ms, utc_iso);
        cJSON_AddStringToObject(root, "utc", utc_iso);
    }

    if (sample->flags & SAMPLE_FLAG_VALID) {
        cJSON_AddNumberToObject(root, "temp_c", round(sample->temperature * 100.0) / 100.0);
        cJSON_AddNumberToObject(root, "hum_pct", round(sample->humidity * 100.0) / 100.0);
    } else {
        cJSON_AddStringToObject(root, "error", "sensor_offline");
    }

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json_str;                      /* caller frees it */
}

static bool publish_sample(const sensor_sample_t *sample) {
    char topic_base[64], topic[96];
    config_get_telemetry_topic(topic_base, sizeof(topic_base));
    snprintf(topic, sizeof(topic), "%sdata", topic_base);

    char *payload = build_telemetry_payload(sample);
    if (!payload) return false;

    system_status_set(SYS_STATUS_TX_ACTIVE);
    int msg_id = esp_mqtt_client_publish(s_mqtt_client, topic, payload, 0, 1, 0);
    free(payload);

    if (msg_id < 0) {
        system_status_clear(SYS_STATUS_TX_ACTIVE);
        return false;
    }
    /* CHANGED: sample->counter -> sample->seq */
    ESP_LOGI(TAG, "Published seq %lu to '%s'", (unsigned long)sample->seq, topic);
    return true;
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)handler_args; (void)base; (void)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            s_broker_connected = true;
            system_status_set(SYS_STATUS_SERVER_UP);
            ESP_LOGI(TAG, "Connected to telemetry broker");
            /* CHANGED: 3000 -> named code */
            oplog_log(OPLOG_LEVEL_INFO, OPLOG_TELEMETRY_CONNECTED, "Telemetry server connected");
            break;

        case MQTT_EVENT_PUBLISHED:
            system_status_clear(SYS_STATUS_TX_ACTIVE);
            break;

        case MQTT_EVENT_DISCONNECTED:
            s_broker_connected = false;
            system_status_clear(SYS_STATUS_SERVER_UP | SYS_STATUS_TX_ACTIVE);
            ESP_LOGW(TAG, "Disconnected from telemetry broker");
            /* CHANGED: 3001 -> named code */
            oplog_log(OPLOG_LEVEL_WARN, OPLOG_TELEMETRY_DISCONNECTED, "Telemetry server disconnected");
            break;

        case MQTT_EVENT_ERROR:
            system_status_clear(SYS_STATUS_TX_ACTIVE);
            ESP_LOGE(TAG, "Telemetry client error");
            break;

        default:
            break;
    }
}

static void telemetry_task(void *arg) {
    (void)arg;
    sensor_sample_t sample;
    for (;;) {
        /* Still waits with a 500 ms timeout: rewritten for RF5'/RF17 (notification from storage) */
        if (xQueueReceive(s_sample_queue, &sample, pdMS_TO_TICKS(500)) == pdTRUE) {
            ring_push(&sample);
        }
        if (!s_mqtt_started && (system_status_get() & SYS_STATUS_WIFI_UP)) {
            esp_mqtt_client_start(s_mqtt_client);
            s_mqtt_started = true;
        }
        while (s_broker_connected && s_count > 0) {
            if (!publish_sample(&s_ring[s_head])) {
                break;
            }
            s_head = (s_head + 1) % STORE_FORWARD_CAPACITY;
            s_count--;
        }
    }
}

static bool uri_scheme_ok(const char *uri) {
    return strncmp(uri, "mqtt://", 7) == 0 || strncmp(uri, "ws://", 5) == 0;
}

esp_err_t telemetry_start(QueueHandle_t sample_queue) {
    if (!sample_queue) return ESP_ERR_INVALID_ARG;
    s_sample_queue = sample_queue;

    char uri[128] = {0};
    config_get_telemetry_uri(uri, sizeof(uri));
    if (!uri_scheme_ok(uri)) {
        ESP_LOGE(TAG, "Telemetry URI missing or with unsupported scheme");
        return ESP_ERR_INVALID_ARG;
    }

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = uri,           /* the client copies the string */
        .network.reconnect_timeout_ms = 5000,
    };
    s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_mqtt_client) {
        ESP_LOGE(TAG, "Failed to init MQTT client");
        return ESP_FAIL;
    }
    esp_mqtt_client_register_event(s_mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    return (xTaskCreate(telemetry_task, "telemetry_task", 4096, NULL, 4, NULL) == pdPASS) ? ESP_OK : ESP_FAIL;
}