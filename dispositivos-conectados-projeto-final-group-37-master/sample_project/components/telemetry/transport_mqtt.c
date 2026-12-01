#include "transport.h"
#include "system_status.h"

#include "mqtt_client.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "MQTT_TRANSPORT";

static esp_mqtt_client_handle_t s_client = NULL;
static const transport_callbacks_t *s_cb = NULL;
static bool s_started = false;
static char s_cmd_topic[96] = "";          /* RF7': econode/<id>/config/set */

static bool mqtt_handles(const char *uri) {
    return uri && (strncmp(uri, "mqtt://", 7) == 0 || strncmp(uri, "ws://", 5) == 0);
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)handler_args; (void)base;
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            if (s_cmd_topic[0] != '\0') {
                /* clean session: subscreve-se de novo a cada ligação */
                esp_mqtt_client_subscribe(s_client, s_cmd_topic, 1);
            }
            s_cb->on_connected();
            break;
        case MQTT_EVENT_PUBLISHED:
            s_cb->on_delivered(event->msg_id);
            break;
        case MQTT_EVENT_DELETED:
            s_cb->on_lost(event->msg_id);
            break;
        case MQTT_EVENT_DATA:
            /* Só mensagens completas no tópico de comando (a config cabe num só fragmento) */
            if (event->topic_len == (int)strlen(s_cmd_topic) &&
                strncmp(event->topic, s_cmd_topic, event->topic_len) == 0) {
                if (event->current_data_offset == 0 && event->data_len == event->total_data_len) {
                    s_cb->on_command(event->data, (size_t)event->data_len);
                } else {
                    ESP_LOGW(TAG, "Config message too large (%d B): ignored", event->total_data_len);
                }
            }
            break;
        case MQTT_EVENT_DISCONNECTED:
            s_cb->on_disconnected();
            break;
        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "MQTT client error");
            break;
        default:
            break;
    }
}

static void on_got_ip(void *arg, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)arg; (void)base; (void)event_id; (void)event_data;
    if (!s_started && s_client && esp_mqtt_client_start(s_client) == ESP_OK) {
        s_started = true;
    }
}

static void on_wifi_lost(void *arg, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)arg; (void)base; (void)event_id; (void)event_data;
    if (s_started && esp_mqtt_client_stop(s_client) == ESP_OK) {
        s_started = false;
        s_cb->on_disconnected();
    }
}

static esp_err_t mqtt_start(const char *uri, const char *cmd_path, const transport_callbacks_t *cb) {
    if (!mqtt_handles(uri) || cb == NULL) return ESP_ERR_INVALID_ARG;
    s_cb = cb;
    snprintf(s_cmd_topic, sizeof(s_cmd_topic), "%s", cmd_path ? cmd_path : "");

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = uri,
        .network.reconnect_timeout_ms = 5000,
    };
    s_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_client) {
        ESP_LOGE(TAG, "Failed to init MQTT client");
        return ESP_FAIL;
    }
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);

    esp_err_t err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip, NULL);
    if (err != ESP_OK) return err;
    err = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_wifi_lost, NULL);
    if (err != ESP_OK) return err;

    if (system_status_get() & SYS_STATUS_WIFI_UP) {
        on_got_ip(NULL, NULL, 0, NULL);
    }
    ESP_LOGI(TAG, "MQTT transport ready (%s), config on '%s'", uri, s_cmd_topic);
    return ESP_OK;
}

static void mqtt_stop(void) {
    esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip);
    esp_event_handler_unregister(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_wifi_lost);
    if (s_client) {
        if (s_started) esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);           /* termina a tarefa do cliente: sem mais eventos */
    }
    s_client = NULL;
    s_started = false;
    ESP_LOGI(TAG, "MQTT transport stopped");
}

static int mqtt_send(const char *path, const char *payload, size_t len) {
    if (!s_client) return -1;
    int msg_id = esp_mqtt_client_publish(s_client, path, payload, (int)len, 1, 0);
    return (msg_id > 0) ? msg_id : -1;
}

const transport_t transport_mqtt = {
    .name = "MQTT",
    .handles = mqtt_handles,
    .start = mqtt_start,
    .stop = mqtt_stop,
    .send = mqtt_send,
    .live = NULL
};