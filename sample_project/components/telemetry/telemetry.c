#include "telemetry.h"
#include "mqtt_client.h"
#include "config.h"
#include "system_status.h"
#include "oplog.h"
#include "sample_data.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "TELEMETRY";

static esp_mqtt_client_handle_t s_mqtt_client = NULL;
static QueueHandle_t s_telemetry_queue = NULL;
static bool s_mqtt_connected = false;

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    esp_mqtt_event_handle_t event = event_data;
    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "Broker MQTT Conectado!");
            s_mqtt_connected = true;
            system_status_set(SYS_STATUS_SERVER_UP); // TFT muda para SRV
            oplog_log(OPLOG_LEVEL_INFO, 3000, "Telemetry server connected");
            break;

        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "Broker MQTT Desconectado!");
            s_mqtt_connected = false;
            system_status_clear(SYS_STATUS_SERVER_UP);
            oplog_log(OPLOG_LEVEL_WARN, 3001, "Telemetry server disconnected");
            break;

        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "Erro no cliente MQTT");
            break;

        default:
            break;
    }
}

static void telemetry_task(void *arg) {
    sensor_sample_t sample;
    char uri[128];
    char topic_base[64];
    char full_topic[80];
    char payload[192];

    config_get_telemetry_topic(topic_base, sizeof(topic_base));
    snprintf(full_topic, sizeof(full_topic), "%sdata", topic_base); // Ex: econode/1036/data
    uint16_t node_id = config_get_node_id();

    for (;;) {
        // Aguarda amostras vindas do sample_hub
        if (xQueueReceive(s_telemetry_queue, &sample, portMAX_DELAY) == pdTRUE) {
            
            // Só publica se o Wi-Fi estiver ligado
            if ((system_status_get() & SYS_STATUS_WIFI_UP) && s_mqtt_client == NULL) {
                if (config_get_telemetry_uri(uri, sizeof(uri)) == ESP_OK && strlen(uri) > 0) {
                    esp_mqtt_client_config_t mqtt_cfg = {
                        .broker.address.uri = uri, // Aceita mqtt:// e ws://
                    };
                    s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
                    esp_mqtt_client_register_event(s_mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
                    esp_mqtt_client_start(s_mqtt_client);
                    ESP_LOGI(TAG, "Cliente MQTT iniciado para o URI: %s", uri);
                }
            }

            // Se o broker estiver pronto e a leitura for válida
            if (s_mqtt_connected && (sample.flags & SAMPLE_FLAG_VALID)) {
                // Formato JSON com versionamento (RF5 / Pág. 4 do guião)
                snprintf(payload, sizeof(payload),
                         "{\"format_version\":%u,\"node_id\":%u,\"timestamp_ms\":%lld,\"counter\":%lu,\"temperature\":%.2f,\"humidity\":%.2f}",
                         sample.format_version,
                         node_id,
                         (long long)sample.timestamp_ms,
                         (unsigned long)sample.counter,
                         sample.temperature,
                         sample.humidity);

                // 1. Pulso Amarelo no LED RGB (RF3: Transmissão)
                system_status_set(SYS_STATUS_TX_ACTIVE);

                // 2. Publicação MQTT
                int msg_id = esp_mqtt_client_publish(s_mqtt_client, full_topic, payload, 0, 1, 0);
                ESP_LOGI(TAG, "Publicado no topico %s (msg_id=%d): %s", full_topic, msg_id, payload);

                // 3. Mantém o LED amarelo durante 150ms para ser perceptível e desliga
                vTaskDelay(pdMS_TO_TICKS(150));
                system_status_clear(SYS_STATUS_TX_ACTIVE);
            }
        }
    }
}

esp_err_t telemetry_start(QueueHandle_t sample_queue) {
    if (!sample_queue) return ESP_ERR_INVALID_ARG;
    s_telemetry_queue = sample_queue;
    return (xTaskCreate(telemetry_task, "telemetry_task", 4096, NULL, 4, NULL) == pdPASS) ? ESP_OK : ESP_FAIL;
}