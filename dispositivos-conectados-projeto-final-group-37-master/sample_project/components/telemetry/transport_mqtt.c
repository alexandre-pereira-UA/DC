#include "transport.h"
#include "system_status.h"

#include "mqtt_client.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "esp_tls.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "MQTT_TRANSPORT";
static unsigned s_connect_failures = 0;
static bool s_is_ws = false;                     

static esp_mqtt_client_handle_t s_client = NULL;
static const transport_callbacks_t *s_cb = NULL;
static bool s_started = false;
static char s_cmd_topic[96] = "";          

// Verifica se o endereço usa MQTT ou WebSocket.
static bool mqtt_handles(const char *uri) {
    return uri && (strncmp(uri, "mqtt://", 7) == 0 || strncmp(uri, "ws://", 5) == 0);
}

// Trata os eventos recebidos do cliente MQTT.
static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)handler_args; (void)base;
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            s_connect_failures = 0;
            if (s_cmd_topic[0] != '\0') {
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
        case MQTT_EVENT_ERROR: {
            s_connect_failures++;
            if (s_connect_failures != 1 && s_connect_failures % 10 != 0) break;
            esp_mqtt_error_codes_t *e = event->error_handle;
            if (e && e->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
                ESP_LOGW(TAG, "Broker refused the connection (code %d)", e->connect_return_code);
            } else if (e && e->esp_tls_last_esp_err == ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT) {
                ESP_LOGW(TAG, "Broker not reachable (timeout)"
                              "Retrying (%u attempts)", s_connect_failures);
            } else if (e && e->esp_transport_sock_errno != 0) {
                ESP_LOGW(TAG, "Cannot connect to the broker (socket error %d). Retrying (%u attempts)",
                         e->esp_transport_sock_errno, s_connect_failures);
            } else {
                ESP_LOGW(TAG, "MQTT connection error. Retrying (%u attempts)", s_connect_failures);
            }
            break;
        }
        default:
            break;
    }
}

// Inicia o cliente MQTT quando o Wi-Fi recebe um endereço IP.
static void on_got_ip(void *arg, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)arg; (void)base; (void)event_id; (void)event_data;
    if (!s_started && s_client && esp_mqtt_client_start(s_client) == ESP_OK) {
        s_started = true;
    }
}

// Para o cliente MQTT quando a ligação Wi-Fi cai.
static void on_wifi_lost(void *arg, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)arg; (void)base; (void)event_id; (void)event_data;
    if (s_started && esp_mqtt_client_stop(s_client) == ESP_OK) {
        s_started = false;
        s_cb->on_disconnected();
    }
}

// Prepara o cliente MQTT e regista os eventos de rede.
static esp_err_t mqtt_start(const char *uri, const char *cmd_path, const transport_callbacks_t *cb) {
    esp_log_level_set("esp-tls", ESP_LOG_NONE);
    esp_log_level_set("transport_base", ESP_LOG_NONE);
    esp_log_level_set("transport", ESP_LOG_NONE);
    esp_log_level_set("mqtt_client", ESP_LOG_NONE);
    s_connect_failures = 0;
    if (!mqtt_handles(uri) || cb == NULL) return ESP_ERR_INVALID_ARG;
    s_is_ws = (strncmp(uri, "ws://", 5) == 0);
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
        ESP_LOGI(TAG, "%s transport started (%s), config on '%s'", s_is_ws ? "WS" : "MQTT", uri, s_cmd_topic);
    }
    ESP_LOGI(TAG, "MQTT transport ready (%s), config on '%s'", uri, s_cmd_topic);
    return ESP_OK;
}

// Para o cliente MQTT e remove os eventos registados.
static void mqtt_stop(void) {
    esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip);
    esp_event_handler_unregister(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_wifi_lost);
    if (s_client) {
        if (s_started) esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);       
        ESP_LOGI(TAG, "%s transport stopped", s_is_ws ? "WS" : "MQTT");    
    }
    s_client = NULL;
    s_started = false;
    ESP_LOGI(TAG, "MQTT transport stopped");
}

// Envia uma mensagem pelo cliente MQTT.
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