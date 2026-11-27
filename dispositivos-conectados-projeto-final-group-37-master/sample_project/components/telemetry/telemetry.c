#include "telemetry.h"
#include "sample_data.h"
#include "storage.h"
#include "system_status.h"
#include "config.h"
#include "oplog.h"

#include "transport.h"
#include "cJSON.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <math.h>
#include <time.h>

static const char *TAG = "TELEMETRY";


#define TX_WINDOW       4                  
#define ACK_QUEUE_LEN   (TX_WINDOW * 2)     
#define PEEK_MAX        (TX_WINDOW * 2)

typedef struct {
    int      msg_id;                        
    uint32_t seq;
    bool     acked;
} inflight_t;

static const transport_t *const s_transports[] = { &transport_mqtt, &transport_coap };
static const transport_t *s_transport = NULL;

static TaskHandle_t s_task = NULL;
static QueueHandle_t s_ack_queue = NULL;
static volatile bool s_broker_connected = false;
static volatile uint32_t s_epoch = 0;      

static inflight_t s_inflight[TX_WINDOW];
static size_t s_inflight_count = 0;
static bool s_have_last_sent = false;
static uint32_t s_last_sent_seq = 0;


static void utc_to_iso(int64_t utc_ms, char out[25]) {
    time_t secs = (time_t)(utc_ms / 1000);
    struct tm tm;
    gmtime_r(&secs, &tm);
    snprintf(out, 25, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
             (unsigned)(tm.tm_year + 1900) % 10000u, (unsigned)(tm.tm_mon + 1) % 100u,
             (unsigned)tm.tm_mday % 100u, (unsigned)tm.tm_hour % 100u, (unsigned)tm.tm_min % 100u,
             (unsigned)tm.tm_sec % 100u, (unsigned)(utc_ms % 1000) % 1000u);
}

static char *build_telemetry_payload(const sensor_sample_t *sample) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;

    cJSON_AddNumberToObject(root, "format_version", sample->format_version);
    cJSON_AddNumberToObject(root, "node_id", config_get_node_id());
    cJSON_AddNumberToObject(root, "seq", sample->seq);
    cJSON_AddNumberToObject(root, "pending", storage_get_pending_count());  
    cJSON_AddNumberToObject(root, "uptime_ms", (double)sample->uptime_ms);

    if (sample->flags & SAMPLE_FLAG_TIME_VALID) {
        cJSON_AddNumberToObject(root, "utc_ms", (double)sample->utc_ms);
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
    return json_str;                 
}

static int publish_sample(const sensor_sample_t *sample) {
    char topic_base[64], topic[96];
    config_get_telemetry_topic(topic_base, sizeof(topic_base));
    snprintf(topic, sizeof(topic), "%sdata", topic_base);

    char *payload = build_telemetry_payload(sample);
    if (!payload) return -1;

    int msg_id = s_transport->send(topic, payload, strlen(payload));
    free(payload);
    if (msg_id < 0) return -1;

    system_status_set(SYS_STATUS_TX_ACTIVE);
    ESP_LOGI(TAG, "Sent seq %lu (id %d) over %s, waiting for confirmation",
             (unsigned long)sample->seq, msg_id, s_transport->name);
    return msg_id;
}


static void reset_inflight(void) {
    int dropped;
    while (xQueueReceive(s_ack_queue, &dropped, 0) == pdTRUE) {
    }
    s_inflight_count = 0;
    s_have_last_sent = false;
    system_status_clear(SYS_STATUS_TX_ACTIVE);
}

static void process_acks(void) {
    int msg_id;
    while (xQueueReceive(s_ack_queue, &msg_id, 0) == pdTRUE) {
        for (size_t i = 0; i < s_inflight_count; i++) {
            if (s_inflight[i].msg_id == msg_id) {
                s_inflight[i].acked = true;
                break;
            }
        }
    }

    size_t done = 0;
    while (done < s_inflight_count && s_inflight[done].acked) {
        done++;
    }
    if (done == 0) return;

    uint32_t ack_seq = s_inflight[done - 1].seq;
    esp_err_t err = storage_ack_up_to(ack_seq);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Delivered up to seq %lu (%lu pending)",
                 (unsigned long)ack_seq, (unsigned long)storage_get_pending_count());
    } else {
        ESP_LOGW(TAG, "ack_up_to(%lu) failed: %s", (unsigned long)ack_seq, esp_err_to_name(err));
        return;
    }

    memmove(s_inflight, s_inflight + done, (s_inflight_count - done) * sizeof(inflight_t));
    s_inflight_count -= done;
    if (s_inflight_count == 0) {
        system_status_clear(SYS_STATUS_TX_ACTIVE);
    }
}

static void send_pending(void) {
    if (!s_broker_connected || s_inflight_count >= TX_WINDOW) return;

    sensor_sample_t batch[PEEK_MAX];
    size_t n = 0;
    if (storage_peek_pending(batch, PEEK_MAX, &n) != ESP_OK) return;   

    for (size_t i = 0; i < n && s_inflight_count < TX_WINDOW; i++) {
        if (s_have_last_sent && batch[i].seq <= s_last_sent_seq) {
            continue;                       
        }
        int msg_id = publish_sample(&batch[i]);
        if (msg_id < 0) break;              
        s_inflight[s_inflight_count++] = (inflight_t){ .msg_id = msg_id, .seq = batch[i].seq, .acked = false };
        s_last_sent_seq = batch[i].seq;
        s_have_last_sent = true;
    }
}

static void telemetry_task(void *arg) {
    (void)arg;
    uint32_t seen_epoch = s_epoch;
    for (;;) {

        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        if (s_epoch != seen_epoch) {
            seen_epoch = s_epoch;
            reset_inflight();
        }
        process_acks();
        send_pending();
    }
}


static void on_connected(void) {
    s_broker_connected = true;
    s_epoch++;                              
    system_status_set(SYS_STATUS_SERVER_UP);
    ESP_LOGI(TAG, "Connected to telemetry server (%s)", s_transport->name);
    oplog_log(OPLOG_LEVEL_INFO, OPLOG_TELEMETRY_CONNECTED, "Telemetry server connected");
    xTaskNotifyGive(s_task);
}

static void on_disconnected(void) {
    bool was_connected = s_broker_connected;
    s_broker_connected = false;
    system_status_clear(SYS_STATUS_SERVER_UP | SYS_STATUS_TX_ACTIVE);
    if (was_connected) {                    
        ESP_LOGW(TAG, "Disconnected from telemetry server");
        oplog_log(OPLOG_LEVEL_WARN, OPLOG_TELEMETRY_DISCONNECTED, "Telemetry server disconnected");
    }
}

static void on_delivered(int id) {
    if (xQueueSend(s_ack_queue, &id, 0) != pdTRUE) {
        s_epoch++;                         
    }
    xTaskNotifyGive(s_task);
}

static void on_lost(int id) {
    ESP_LOGW(TAG, "id %d not confirmed: resending from the cursor", id);
    s_epoch++;
    xTaskNotifyGive(s_task);
}

static const transport_callbacks_t s_callbacks = {
    .on_connected = on_connected,
    .on_disconnected = on_disconnected,
    .on_delivered = on_delivered,
    .on_lost = on_lost,
};

static const transport_t *transport_for(const char *uri) {
    for (size_t i = 0; i < sizeof(s_transports) / sizeof(s_transports[0]); i++) {
        if (s_transports[i]->handles(uri)) return s_transports[i];
    }
    return NULL;
}

esp_err_t telemetry_start(void) {
    char uri[128] = {0};
    config_get_telemetry_uri(uri, sizeof(uri));
    s_transport = transport_for(uri);
    if (s_transport == NULL) {
        ESP_LOGE(TAG, "Telemetry URI missing or with unsupported scheme");
        return ESP_ERR_INVALID_ARG;
    }

    s_ack_queue = xQueueCreate(ACK_QUEUE_LEN, sizeof(int));
    if (!s_ack_queue) return ESP_ERR_NO_MEM;

    if (xTaskCreate(telemetry_task, "telemetry_task", 4096, NULL, 4, &s_task) != pdPASS) return ESP_FAIL;

    esp_err_t err = storage_set_pending_listener(s_task);
    if (err != ESP_OK) return err;

    return s_transport->start(uri, &s_callbacks);
}