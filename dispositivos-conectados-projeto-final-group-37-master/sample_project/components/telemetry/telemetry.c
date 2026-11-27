#include "telemetry.h"
#include "sample_data.h"
#include "storage.h"
#include "system_status.h"
#include "config.h"
#include "oplog.h"

#include "mqtt_client.h"
#include "esp_event.h"
#include "esp_netif.h"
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

/*
 * RF5' / RF17: the SD queue is the only source of telemetry.
 * - storage signals "there are pending records" with a task notification (signal only, no data);
 * - the data is read with storage_peek_pending(), oldest first;
 * - a record is delivered only when its PUBACK (QoS 1) arrives: then storage_ack_up_to(seq)
 *   moves the persistent cursor (cursor.dat), so the state survives a reboot (RF4').
 * Until the PUBACK the record stays pending; after a reconnection everything not confirmed is
 * sent again from the cursor (at-least-once; duplicates are recognised by seq).
 */
#define TX_WINDOW       4                   /* records published and waiting for PUBACK at once */
#define ACK_QUEUE_LEN   (TX_WINDOW * 2)     /* msg_id of each PUBACK, from the MQTT task */
#define PEEK_MAX        (TX_WINDOW * 2)

typedef struct {
    int      msg_id;
    uint32_t seq;
    bool     acked;
} inflight_t;

static esp_mqtt_client_handle_t s_mqtt_client = NULL;
static TaskHandle_t s_task = NULL;
static QueueHandle_t s_ack_queue = NULL;
static volatile bool s_broker_connected = false;
static volatile uint32_t s_epoch = 0;       /* +1 when in-flight records must be sent again */
static bool s_mqtt_started = false;

/* Owned by telemetry_task only. In seq order: [0] is the oldest record in flight. */
static inflight_t s_inflight[TX_WINDOW];
static size_t s_inflight_count = 0;
static bool s_have_last_sent = false;
static uint32_t s_last_sent_seq = 0;

/* ---------- payload ---------- */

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
    return json_str;                        /* caller frees it */
}

/* Returns the MQTT msg_id (> 0) or -1. Publishing is not delivery: that is the PUBACK. */
static int publish_sample(const sensor_sample_t *sample) {
    char topic_base[64], topic[96];
    config_get_telemetry_topic(topic_base, sizeof(topic_base));
    snprintf(topic, sizeof(topic), "%sdata", topic_base);

    char *payload = build_telemetry_payload(sample);
    if (!payload) return -1;

    int msg_id = esp_mqtt_client_publish(s_mqtt_client, topic, payload, 0, 1, 0);
    free(payload);
    if (msg_id < 0) return -1;

    system_status_set(SYS_STATUS_TX_ACTIVE);
    ESP_LOGI(TAG, "Published seq %lu (msg_id %d), waiting for PUBACK", (unsigned long)sample->seq, msg_id);
    return msg_id;
}

/* ---------- delivery state (telemetry_task only) ---------- */

/* Forget what was in flight: it is still pending on the SD and is sent again from the cursor. */
static void reset_inflight(void) {
    int dropped;
    while (xQueueReceive(s_ack_queue, &dropped, 0) == pdTRUE) {
        /* PUBACKs of a previous connection: no longer matched */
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

    /* The cursor only moves over a run of confirmed records starting at the oldest,
     * so a later PUBACK never marks an earlier unconfirmed record as delivered. */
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
        /* the records stay pending; the next successful ack_up_to covers them (cumulative) */
        ESP_LOGW(TAG, "ack_up_to(%lu) failed: %s", (unsigned long)ack_seq, esp_err_to_name(err));
    }

    memmove(s_inflight, s_inflight + done, (s_inflight_count - done) * sizeof(inflight_t));
    s_inflight_count -= done;
    if (s_inflight_count == 0) {
        system_status_clear(SYS_STATUS_TX_ACTIVE);
    }
}

/* Fills the window with the oldest pending records that are not in flight yet (RF17: in order). */
static void send_pending(void) {
    if (!s_broker_connected || s_inflight_count >= TX_WINDOW) return;

    sensor_sample_t batch[PEEK_MAX];
    size_t n = 0;
    if (storage_peek_pending(batch, PEEK_MAX, &n) != ESP_OK) return;   /* no card: nothing to send */

    for (size_t i = 0; i < n && s_inflight_count < TX_WINDOW; i++) {
        if (s_have_last_sent && batch[i].seq <= s_last_sent_seq) {
            continue;                       /* already published, waiting for its PUBACK */
        }
        int msg_id = publish_sample(&batch[i]);
        if (msg_id < 0) break;              /* client busy: retried on the next signal */
        s_inflight[s_inflight_count++] = (inflight_t){ .msg_id = msg_id, .seq = batch[i].seq, .acked = false };
        s_last_sent_seq = batch[i].seq;
        s_have_last_sent = true;
    }
}

static void telemetry_task(void *arg) {
    (void)arg;
    uint32_t seen_epoch = s_epoch;
    for (;;) {
        /* Woken by storage (new record stored), by a PUBACK or by a (re)connection.
         * The notification is only a signal: it carries no data, and there is no polling. */
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        if (s_epoch != seen_epoch) {
            seen_epoch = s_epoch;
            reset_inflight();
        }
        process_acks();
        send_pending();
    }
}

/* ---------- MQTT and network events (other tasks: keep them short) ---------- */

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)handler_args; (void)base;
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            s_broker_connected = true;
            s_epoch++;                      /* resend from the cursor whatever was not confirmed */
            system_status_set(SYS_STATUS_SERVER_UP);
            ESP_LOGI(TAG, "Connected to telemetry broker");
            oplog_log(OPLOG_LEVEL_INFO, OPLOG_TELEMETRY_CONNECTED, "Telemetry server connected");
            xTaskNotifyGive(s_task);
            break;

        case MQTT_EVENT_PUBLISHED: {        /* PUBACK received for event->msg_id */
            int msg_id = event->msg_id;
            if (xQueueSend(s_ack_queue, &msg_id, 0) != pdTRUE) {
                s_epoch++;                  /* cannot happen with this queue size; resend to be safe */
            }
            xTaskNotifyGive(s_task);
            break;
        }

        case MQTT_EVENT_DELETED:            /* dropped from the client outbox without PUBACK */
            ESP_LOGW(TAG, "msg_id %d expired without PUBACK: resending", event->msg_id);
            s_epoch++;
            xTaskNotifyGive(s_task);
            break;

        case MQTT_EVENT_DISCONNECTED:
            s_broker_connected = false;
            system_status_clear(SYS_STATUS_SERVER_UP | SYS_STATUS_TX_ACTIVE);
            ESP_LOGW(TAG, "Disconnected from telemetry broker");
            oplog_log(OPLOG_LEVEL_WARN, OPLOG_TELEMETRY_DISCONNECTED, "Telemetry server disconnected");
            break;

        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "Telemetry client error");
            break;

        default:
            break;
    }
}

/* The client is started once, when the station gets an IP; esp-mqtt reconnects by itself. */
static void on_got_ip(void *arg, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)arg; (void)base; (void)event_id; (void)event_data;
    if (!s_mqtt_started && esp_mqtt_client_start(s_mqtt_client) == ESP_OK) {
        s_mqtt_started = true;
    }
}

static bool uri_scheme_ok(const char *uri) {
    return strncmp(uri, "mqtt://", 7) == 0 || strncmp(uri, "ws://", 5) == 0;
}

esp_err_t telemetry_start(void) {
    char uri[128] = {0};
    config_get_telemetry_uri(uri, sizeof(uri));
    if (!uri_scheme_ok(uri)) {
        ESP_LOGE(TAG, "Telemetry URI missing or with unsupported scheme");
        return ESP_ERR_INVALID_ARG;
    }

    s_ack_queue = xQueueCreate(ACK_QUEUE_LEN, sizeof(int));
    if (!s_ack_queue) return ESP_ERR_NO_MEM;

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

    if (xTaskCreate(telemetry_task, "telemetry_task", 4096, NULL, 4, &s_task) != pdPASS) return ESP_FAIL;

    /* storage wakes this task whenever a record is stored (signal only, spec v2 section 5) */
    esp_err_t err = storage_set_pending_listener(s_task);
    if (err != ESP_OK) return err;

    err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip, NULL);
    if (err != ESP_OK) return err;
    if (system_status_get() & SYS_STATUS_WIFI_UP) {
        on_got_ip(NULL, NULL, 0, NULL);     /* Wi-Fi was already up */
    }
    return ESP_OK;
}