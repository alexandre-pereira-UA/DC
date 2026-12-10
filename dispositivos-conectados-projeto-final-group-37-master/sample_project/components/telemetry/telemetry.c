#include "telemetry.h"
#include "sample_data.h"
#include "storage.h"
#include "system_status.h"
#include "config.h"
#include "oplog.h"
#include "power_source.h"
#include "board_pins.h"
#include "driver/gpio.h"
#include "esp_timer.h"

#include "transport.h"
#include "cJSON.h"
#include "esp_event.h"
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
#define URI_MAX_LEN     128

typedef struct {
    int      msg_id;
    uint32_t seq;
    bool     acked;
} inflight_t;

static const transport_t *const s_transports[] = { &transport_mqtt, &transport_coap };

static const transport_t *s_transport = NULL;
static char s_uri[URI_MAX_LEN] = "";
static uint32_t s_psk_hash = 0;                    
static inflight_t s_inflight[TX_WINDOW];
static size_t s_inflight_count = 0;
static bool s_have_last_sent = false;
static uint32_t s_last_sent_seq = 0;

static TaskHandle_t s_task = NULL;
static QueueHandle_t s_ack_queue = NULL;
static volatile bool s_broker_connected = false;
static volatile uint32_t s_epoch = 0;
static volatile bool s_reconfigure = false;       
static volatile bool s_echo_pending = false;      
static volatile int s_echo_id = -1;
static QueueHandle_t s_live_queue = NULL;         


// Converte a hora UTC em texto.
static void utc_to_iso(int64_t utc_ms, char out[25]) {
    time_t secs = (time_t)(utc_ms / 1000);
    struct tm tm;
    gmtime_r(&secs, &tm);
    snprintf(out, 25, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
             (unsigned)(tm.tm_year + 1900) % 10000u, (unsigned)(tm.tm_mon + 1) % 100u,
             (unsigned)tm.tm_mday % 100u, (unsigned)tm.tm_hour % 100u, (unsigned)tm.tm_min % 100u,
             (unsigned)tm.tm_sec % 100u, (unsigned)(utc_ms % 1000) % 1000u);
}

// Cria o JSON com os dados de uma medição.
static char *build_telemetry_payload(const sensor_sample_t *sample) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;

    cJSON_AddNumberToObject(root, "format_version", sample->format_version);
    cJSON_AddNumberToObject(root, "node_id", config_get_node_id());
    cJSON_AddNumberToObject(root, "seq", sample->seq);
    cJSON_AddNumberToObject(root, "pending", storage_get_pending_count());
    cJSON_AddNumberToObject(root, "battery_pct", power_source_get_level());   
    cJSON_AddStringToObject(root, "power_source", power_source_name());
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

// Junta o tópico base ao caminho indicado.
static void make_path(char *out, size_t len, const char *suffix) {
    char base[64] = "";
    config_get_telemetry_topic(base, sizeof(base));     
    snprintf(out, len, "%s%s", base, suffix);
}


#define STATS_EVERY            10      
#define DTLS_RECORD_OVERHEAD   29     

// Devolve quantos bytes ocupa um número codificado.

typedef struct {
    uint32_t sent;             
    uint32_t resent;            
    uint32_t delivered;         
    uint32_t lost;              
    uint64_t payload_bytes;     
    uint64_t message_bytes;     
    uint32_t restores;         
    uint64_t restore_ms_sum;
    uint32_t restore_ms_max;
    uint32_t restore_ms_last;
} link_stats_t;

static link_stats_t s_stats;
static volatile uint32_t s_down_since_ms = 0;  
static volatile uint32_t s_lost_pending = 0;  
static uint32_t s_max_sent_seq = 0;
static bool s_any_sent = false;
static uint32_t s_delivered_at_last_report = 0;
static bool s_marker = false;

static size_t varint_len(size_t v) {    
    return v < 128 ? 1 : v < 16384 ? 2 : v < 2097152 ? 3 : 4;
}

// Calcula o tamanho de uma opção CoAP.
static size_t coap_option_len(uint32_t delta, size_t len) {
    size_t n = 1;
    n += delta < 13 ? 0 : delta < 269 ? 1 : 2;
    n += len < 13 ? 0 : len < 269 ? 1 : 2;
    return n + len;
}

// Estima o tamanho da mensagem enviada e da confirmação recebida.
static size_t message_size(const char *uri, const char *path, size_t payload_len) {
    if (strncmp(uri, "mqtt://", 7) == 0 || strncmp(uri, "ws://", 5) == 0) {
        size_t rl = 2 + strlen(path) + 2 + payload_len;      
        size_t publish = 1 + varint_len(rl) + rl;
        size_t puback = 4;
        if (uri[0] == 'w') {                                   
            publish += 2 + (publish < 126 ? 0 : 2) + 4;      
            puback += 2;
        }
        return publish + puback;
    }
    size_t pdu = 4 + 4, last = 0;
    const char *p = path;
    while (*p) {
        while (*p == '/') p++;
        size_t n = strcspn(p, "/");
        if (n) { pdu += coap_option_len(11 - last, n); last = 11; }
        p += n;
    }
    pdu += coap_option_len(12 - last, 1) + 1 + payload_len;
    size_t ack = 8;
    if (strncmp(uri, "coaps://", 8) == 0) {
        pdu += DTLS_RECORD_OVERHEAD;
        ack += DTLS_RECORD_OVERHEAD;
    }
    return pdu + ack;
}


// Liga ou desliga o pino usado para marcar uma transmissão.
static void marker(bool on) {
#ifdef PIN_PPK_MARKER
    if (on != s_marker) gpio_set_level(PIN_PPK_MARKER, on);
#endif
    s_marker = on;
}

// Mostra um resumo das estatísticas da ligação.
static void stats_report(const char *why) {
    const link_stats_t *st = &s_stats;
    uint32_t n = st->sent ? st->sent : 1;
    ESP_LOGI(TAG, "[%s] %s: delivered=%lu sent=%lu resent=%lu unacked=%lu | per reading: payload %lu B, "
             "protocol %lu B (send+ack, no IP) | restore: n=%lu last=%lu ms avg=%lu ms max=%lu ms",
             s_uri[0] ? s_uri : "-", why,
             (unsigned long)st->delivered, (unsigned long)st->sent, (unsigned long)st->resent,
             (unsigned long)st->lost,
             (unsigned long)(st->payload_bytes / n), (unsigned long)(st->message_bytes / n),
             (unsigned long)st->restores, (unsigned long)st->restore_ms_last,
             (unsigned long)(st->restores ? st->restore_ms_sum / st->restores : 0),
             (unsigned long)st->restore_ms_max);
}

// Limpa as estatísticas da ligação.
static void stats_reset(void) {
    memset(&s_stats, 0, sizeof(s_stats));
    s_delivered_at_last_report = 0;
    s_down_since_ms = 0;
    s_lost_pending = 0;
}

// Devolve o tempo desde o arranque, em milissegundos.
static uint32_t now_ms(void) {
    uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000);
    return ms ? ms : 1;                         
}

// Devolve o nome curto do tipo de ligação usado.
static const char *label_for(const char *uri) {
    if (strncmp(uri, "coaps://", 8) == 0) return "CoAPS";
    if (strncmp(uri, "coap://", 7) == 0)  return "CoAP";
    if (strncmp(uri, "ws://", 5) == 0)    return "WS";
    if (strncmp(uri, "mqtt://", 7) == 0)  return "MQTT";
    return "?";
}

// Envia uma medição e atualiza as estatísticas.
static int publish_sample(const sensor_sample_t *sample) {
    char topic[96];
    make_path(topic, sizeof(topic), "data");

    char *payload = build_telemetry_payload(sample);
    if (!payload) return -1;

    size_t payload_len = strlen(payload);
    marker(true);
    system_status_set(SYS_STATUS_TX_ACTIVE);       
    int msg_id = s_transport->send(topic, payload, payload_len);
    system_status_clear(SYS_STATUS_TX_ACTIVE);     
    cJSON_free(payload);
    if (msg_id < 0) return -1;

    s_stats.sent++;
    s_stats.payload_bytes += payload_len;
    s_stats.message_bytes += message_size(s_uri, topic, payload_len);
    if (s_any_sent && sample->seq <= s_max_sent_seq) s_stats.resent++;
    if (!s_any_sent || sample->seq > s_max_sent_seq) s_max_sent_seq = sample->seq;
    s_any_sent = true;

    ESP_LOGI(TAG, "Sent seq %lu (id %d) over %s, waiting for confirmation",
             (unsigned long)sample->seq, msg_id, label_for(s_uri));
    return msg_id;
}

// Envia ao servidor a configuração atual do dispositivo.
static void send_echo(void) {
    if (!s_echo_pending || !s_broker_connected || s_transport == NULL) return;
    char *echo = config_build_echo();
    if (echo == NULL) return;
    char path[96];
    make_path(path, sizeof(path), "config/state");
    int id = s_transport->send(path, echo, strlen(echo));
    cJSON_free(echo);
    if (id >= 0) {
        s_echo_id = id;
        s_echo_pending = false;
        ESP_LOGI(TAG, "Config echo sent (id %d)", id);
    }
}


// Limpa as medições enviadas que ainda aguardam confirmação.
static void reset_inflight(void) {
    int dropped;
    while (xQueueReceive(s_ack_queue, &dropped, 0) == pdTRUE) {
    }
    s_inflight_count = 0;
    s_have_last_sent = false;
    marker(false);
}

// Trata as confirmações recebidas e marca os dados como enviados.
static void process_acks(void) {
    uint32_t lost = s_lost_pending;            
    if (lost) {
        s_lost_pending = 0;
        s_stats.lost += lost;
    }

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
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ack_up_to(%lu) failed: %s", (unsigned long)ack_seq, esp_err_to_name(err));
        return;                                    
    }
    ESP_LOGI(TAG, "Delivered up to seq %lu (%lu pending)",
             (unsigned long)ack_seq, (unsigned long)storage_get_pending_count());

    memmove(s_inflight, s_inflight + done, (s_inflight_count - done) * sizeof(inflight_t));
    s_inflight_count -= done;

    s_stats.delivered += done;
    if (s_inflight_count == 0) marker(false);

    uint32_t down = s_down_since_ms;
    if (down != 0) {
        uint32_t ms = now_ms() - down;
        s_down_since_ms = 0;
        s_stats.restores++;
        s_stats.restore_ms_sum += ms;
        s_stats.restore_ms_last = ms;
        if (ms > s_stats.restore_ms_max) s_stats.restore_ms_max = ms;
        ESP_LOGI(TAG, "RF16 [%s] link restored: %lu ms from loss detection to first confirmed delivery",
                 s_uri, (unsigned long)ms);
    }
    if (s_stats.delivered - s_delivered_at_last_report >= STATS_EVERY) {
        s_delivered_at_last_report = s_stats.delivered;
        stats_report("summary");
    }
}

// Envia medições guardadas enquanto houver espaço na janela de envio.
static void send_pending(void) {
    if (!s_broker_connected || s_transport == NULL || s_inflight_count >= TX_WINDOW) return;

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

static const transport_callbacks_t s_callbacks;

// Escolhe o tipo de ligação que corresponde ao endereço.
static const transport_t *transport_for(const char *uri) {
    for (size_t i = 0; i < sizeof(s_transports) / sizeof(s_transports[0]); i++) {
        if (s_transports[i]->handles(uri)) return s_transports[i];
    }
    return NULL;
}

// Calcula um valor para detetar mudanças nas credenciais CoAP.
static uint32_t current_psk_hash(void) {
    char id[65] = "", key[65] = "";
    config_get_coap_psk(id, sizeof(id), key, sizeof(key));
    uint32_t h = 5381;                             
    for (const char *p = id; *p; p++) h = h * 33u + (uint8_t)*p;
    h = h * 33u + 0xFFu;
    for (const char *p = key; *p; p++) h = h * 33u + (uint8_t)*p;
    memset(key, 0, sizeof(key));
    return h;
}

// Atualiza a ligação quando mudam as definições de telemetria.
static void apply_transport_config(void) {
    char uri[URI_MAX_LEN] = "";
    config_get_telemetry_uri(uri, sizeof(uri));
    uint32_t psk_hash = current_psk_hash();
    if (s_transport != NULL && strcmp(uri, s_uri) == 0 && psk_hash == s_psk_hash) return;

    const transport_t *next = transport_for(uri);
    if (s_transport != NULL) {
        ESP_LOGI(TAG, "Telemetry URI changed: %s -> %s (%s)", label_for(s_uri), label_for(uri), uri);
        stats_report("final");
        s_transport->stop();
        s_transport = NULL;
        if (s_broker_connected) {
            s_broker_connected = false;
            system_status_clear(SYS_STATUS_SERVER_UP);
        }
    }
    reset_inflight();
    stats_reset();
    snprintf(s_uri, sizeof(s_uri), "%s", uri);
    s_psk_hash = psk_hash;

    if (next == NULL) {
        ESP_LOGW(TAG, "No telemetry transport for URI '%s' (waiting for configuration)", uri);
        return;
    }
    char cmd_path[96];
    make_path(cmd_path, sizeof(cmd_path), "config/set");
    esp_err_t err = next->start(uri, cmd_path, &s_callbacks);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s transport failed to start: %s", label_for(uri), esp_err_to_name(err));
        return;
    }
    s_transport = next;
    ESP_LOGI(TAG, "Telemetry over %s (%lu records pending)", label_for(uri),
             (unsigned long)storage_get_pending_count());
}

// Envia aos observadores a medição mais recente da fila.
static void forward_live(void) {
    sensor_sample_t sample;
    bool have = false;
    while (s_live_queue && xQueueReceive(s_live_queue, &sample, 0) == pdTRUE) {
        have = true;                                
    }
    if (!have || s_transport == NULL || s_transport->live == NULL) return;
    char *json = build_telemetry_payload(&sample);
    if (json) {
        s_transport->live(json, strlen(json));
        cJSON_free(json);
    }
}


// Trata avisos da ligação e coordena o envio de dados.
static void telemetry_task(void *arg) {
    (void)arg;
    uint32_t seen_epoch = s_epoch;
    apply_transport_config();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        if (s_reconfigure) {
            s_reconfigure = false;
            apply_transport_config();
        }
        if (s_epoch != seen_epoch) {
            seen_epoch = s_epoch;
            reset_inflight();
        }
        forward_live();
        process_acks();
        send_echo();
        send_pending();
    }
}


// Atualiza o estado do sistema quando a ligação é estabelecida.
static void on_connected(void) {
    s_broker_connected = true;
    s_epoch++;
    s_echo_pending = true;                          
    system_status_set(SYS_STATUS_SERVER_UP);
    ESP_LOGI(TAG, "Connected to telemetry server");
    oplog_log(OPLOG_LEVEL_INFO, OPLOG_TELEMETRY_CONNECTED, "Telemetry server connected");
    config_network_confirmed();                    
    xTaskNotifyGive(s_task);
}

// Atualiza o estado do sistema quando a ligação termina.
static void on_disconnected(void) {
    bool was_connected = s_broker_connected;
    s_broker_connected = false;
    system_status_clear(SYS_STATUS_SERVER_UP | SYS_STATUS_TX_ACTIVE);
    if (was_connected) {
        if (s_down_since_ms == 0) s_down_since_ms = now_ms();   
        ESP_LOGW(TAG, "Disconnected from telemetry server");
        oplog_log(OPLOG_LEVEL_WARN, OPLOG_TELEMETRY_DISCONNECTED, "Telemetry server disconnected");
    }
}

// Guarda a confirmação de entrega para ser tratada pela tarefa.
static void on_delivered(int id) {
    if (id == s_echo_id) {                        
        s_echo_id = -1;
        return;
    }
    if (xQueueSend(s_ack_queue, &id, 0) != pdTRUE) {
        s_epoch++;
    }
    xTaskNotifyGive(s_task);
}

// Regista uma falha de envio para tentar enviar os dados novamente.
static void on_lost(int id) {
    if (id == s_echo_id) {
        s_echo_id = -1;
        s_echo_pending = true;                     
        return;
    }
    ESP_LOGW(TAG, "id %d not confirmed: resending from the cursor", id);
    s_lost_pending++;                               
    s_epoch++;
    xTaskNotifyGive(s_task);
}

// Envia a configuração recebida para ser tratada.
static void on_command(const char *data, size_t len) {
    ESP_LOGI(TAG, "Config received over telemetry (%u B)", (unsigned)len);
    if (config_submit_json(data, len, CONFIG_SRC_TELEMETRY) != ESP_OK) {
        ESP_LOGW(TAG, "Config message dropped (too large or busy)");
    }
}

static const transport_callbacks_t s_callbacks = {
    .on_connected = on_connected,
    .on_disconnected = on_disconnected,
    .on_delivered = on_delivered,
    .on_lost = on_lost,
    .on_command = on_command,
};

// Avisa a tarefa quando há uma mudança na configuração.
static void on_config_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg; (void)base; (void)data;
    if (id == CONFIG_EVENT_CHANGED) s_reconfigure = true;
    s_echo_pending = true;
    if (s_task) xTaskNotifyGive(s_task);
}

// Prepara as filas e inicia a tarefa de telemetria.
esp_err_t telemetry_start(QueueHandle_t live_queue) {
    s_live_queue = live_queue;
#ifdef PIN_PPK_MARKER
    gpio_config_t io = { .pin_bit_mask = 1ULL << PIN_PPK_MARKER, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&io);
    gpio_set_level(PIN_PPK_MARKER, 0);
#endif
    s_ack_queue = xQueueCreate(ACK_QUEUE_LEN, sizeof(int));
    if (!s_ack_queue) return ESP_ERR_NO_MEM;

    if (xTaskCreate(telemetry_task, "telemetry_task", 6144, NULL, 4, &s_task) != pdPASS) return ESP_FAIL;

    esp_err_t err = storage_set_pending_listener(s_task);
    if (err != ESP_OK) return err;
    return esp_event_handler_register(CONFIG_EVENT, ESP_EVENT_ANY_ID, on_config_event, NULL);
}
