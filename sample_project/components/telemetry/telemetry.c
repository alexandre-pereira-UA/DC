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

static const char *TAG = "TELEMETRY";

#define STORE_FORWARD_CAPACITY  10

static esp_mqtt_client_handle_t s_mqtt_client = NULL;
static bool s_is_broker_connected = false;
static QueueHandle_t s_sample_queue = NULL;

// Buffer circular de retenção temporária em RAM (Store-and-Forward para RNF2)
static sensor_sample_t s_ring_buffer[STORE_FORWARD_CAPACITY];
static size_t s_ring_count = 0;

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    esp_mqtt_event_handle_t event = event_data;
    (void)event;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            s_is_broker_connected = true;
            system_status_set(SYS_STATUS_SERVER_UP); // No ecrã passa para W:SRV!
            ESP_LOGI(TAG, "Conectado com sucesso ao Servidor de Telemetria!");
            oplog_log(OPLOG_LEVEL_INFO, 3000, "Telemetry server connected");
            break;

        case MQTT_EVENT_DISCONNECTED:
            s_is_broker_connected = false;
            system_status_clear(SYS_STATUS_SERVER_UP); // No ecrã volta para W:ON
            ESP_LOGW(TAG, "Desconectado do Servidor de Telemetria.");
            oplog_log(OPLOG_LEVEL_WARN, 3001, "Telemetry server disconnected");
            break;

        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "Erro no cliente de telemetria");
            break;

        default:
            break;
    }
}

// Cria o payload JSON oficial exigido na Pág. 4 do PDF
static char* build_telemetry_payload(const sensor_sample_t *sample) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;

    cJSON_AddNumberToObject(root, "format_version", sample->format_version);
    cJSON_AddNumberToObject(root, "node_id", config_get_node_id());
    cJSON_AddNumberToObject(root, "timestamp_ms", (double)sample->timestamp_ms);
    cJSON_AddNumberToObject(root, "counter", sample->counter);

    if (sample->flags & SAMPLE_FLAG_VALID) {
        cJSON_AddNumberToObject(root, "temp_c", (double)sample->temperature);
        cJSON_AddNumberToObject(root, "hum_pct", (double)sample->humidity);
    } else {
        cJSON_AddStringToObject(root, "error", "sensor_offline");
    }

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json_str;
}

static void publish_sample(const sensor_sample_t *sample) {
    char topic[96];
    char topic_base[64];
    config_get_telemetry_topic(topic_base, sizeof(topic_base));
    snprintf(topic, sizeof(topic), "%sdata", topic_base); // Ex: econode/1036/data

    char *payload = build_telemetry_payload(sample);
    if (!payload) return;

    // Publica no Broker com QoS 1
    int msg_id = esp_mqtt_client_publish(s_mqtt_client, topic, payload, 0, 1, 0);
    free(payload);

    if (msg_id >= 0) {
        // Sinaliza Transmissão no LED RGB (RF3: Amarelo!)
        system_status_set(SYS_STATUS_TX_ACTIVE);
        vTaskDelay(pdMS_TO_TICKS(300)); // Pulso amarelo visível
        system_status_clear(SYS_STATUS_TX_ACTIVE);
        ESP_LOGI(TAG, "Publicado em '%s' -> Temp: %.2f | Hum: %.2f", 
                 topic, sample->temperature, sample->humidity);
    }
}

static void telemetry_task(void *pvParameters) {
    sensor_sample_t sample;

    while (!(system_status_get() & SYS_STATUS_WIFI_UP)) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    ESP_LOGI(TAG, "Wi-Fi pronto. A iniciar ligacao com o broker MQTT...");
    esp_mqtt_client_start(s_mqtt_client);

    for (;;) {
        if (xQueueReceive(s_sample_queue, &sample, portMAX_DELAY) == pdTRUE) {
            if (s_is_broker_connected) {
                // 1. Despeja primeiro os dados acumulados durante quebras de rede (Store-and-Forward)
                while (s_ring_count > 0) {
                    publish_sample(&s_ring_buffer[--s_ring_count]);
                    vTaskDelay(pdMS_TO_TICKS(50));
                }
                // 2. Publica a amostra em tempo real
                publish_sample(&sample);
            } else {
                // Se a rede estiver em baixo, guarda até 10 amostras na RAM para enviar mais tarde (RNF2)
                if (s_ring_count < STORE_FORWARD_CAPACITY) {
                    s_ring_buffer[s_ring_count++] = sample;
                }
            }
        }
    }
}

esp_err_t telemetry_start(QueueHandle_t sample_queue) {
    if (!sample_queue) return ESP_ERR_INVALID_ARG;
    s_sample_queue = sample_queue;

    char uri[128];
    config_get_telemetry_uri(uri, sizeof(uri));

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = uri,
        .network.reconnect_timeout_ms = 5000,
    };

    s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_mqtt_client) {
        ESP_LOGE(TAG, "Falha ao inicializar o cliente MQTT com o URI: %s", uri);
        return ESP_FAIL;
    }

    esp_mqtt_client_register_event(s_mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);

    xTaskCreate(telemetry_task, "telemetry_task", 4096, NULL, 4, NULL);
    return ESP_OK;
}