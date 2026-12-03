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

/* Só usados pela telemetry_task */
static const transport_t *s_transport = NULL;
static char s_uri[URI_MAX_LEN] = "";
static uint32_t s_psk_hash = 0;                    /* muda a PSK com o mesmo URI: também reinicia */
static inflight_t s_inflight[TX_WINDOW];
static size_t s_inflight_count = 0;
static bool s_have_last_sent = false;
static uint32_t s_last_sent_seq = 0;

static TaskHandle_t s_task = NULL;
static QueueHandle_t s_ack_queue = NULL;
static volatile bool s_broker_connected = false;
static volatile uint32_t s_epoch = 0;
static volatile bool s_reconfigure = false;        /* RF13: CONFIG_CHANGED recebido */
static volatile bool s_echo_pending = false;       /* RF7': eco por enviar */
static volatile int s_echo_id = -1;
static QueueHandle_t s_live_queue = NULL;          /* RF14: cópia de cada leitura nova (dispatcher) */

/* ------------------------------------- payloads -------------------------------------------- */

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
    cJSON_AddNumberToObject(root, "battery_pct", power_source_get_level());   /* RF19 */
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

static void make_path(char *out, size_t len, const char *suffix) {
    char base[64] = "";
    config_get_telemetry_topic(base, sizeof(base));     /* "econode/1036/" */
    snprintf(out, len, "%s%s", base, suffix);
}

/* ------------------------------- RF16: medições por transporte ----------------------------- */

#define STATS_EVERY            10      /* resumo a cada N leituras entregues */
#define DTLS_RECORD_OVERHEAD   29      /* cabeçalho 13 + nonce 8 + tag 8 (AES-128-CCM-8): confirmar no Wireshark */

typedef struct {
    uint32_t sent;              /* envios de leituras (inclui reenvios) */
    uint32_t resent;            /* leituras enviadas mais do que uma vez */
    uint32_t delivered;         /* confirmadas (PUBACK / ACK) */
    uint32_t lost;              /* envios sem confirmação */
    uint64_t payload_bytes;     /* JSON */
    uint64_t message_bytes;     /* mensagem do protocolo (pedido + confirmação), sem IP/TCP/UDP */
    uint32_t restores;          /* restabelecimentos medidos */
    uint64_t restore_ms_sum;
    uint32_t restore_ms_max;
    uint32_t restore_ms_last;
} link_stats_t;

static link_stats_t s_stats;
static volatile uint32_t s_down_since_ms = 0;  /* perda detetada (callback do transporte); 0 = ligado */
static volatile uint32_t s_lost_pending = 0;   /* contados nos callbacks, somados pela tarefa */
static uint32_t s_max_sent_seq = 0;
static bool s_any_sent = false;
static uint32_t s_delivered_at_last_report = 0;
static bool s_marker = false;

static size_t varint_len(size_t v) {    /* "remaining length" do MQTT */
    return v < 128 ? 1 : v < 16384 ? 2 : v < 2097152 ? 3 : 4;
}

static size_t coap_option_len(uint32_t delta, size_t len) {
    size_t n = 1;
    n += delta < 13 ? 0 : delta < 269 ? 1 : 2;
    n += len < 13 ? 0 : len < 269 ? 1 : 2;
    return n + len;
}

/* Bytes do protocolo de aplicação de um envio + a sua confirmação (sem cabeçalhos IP/TCP/UDP) */
static size_t message_size(const char *uri, const char *path, size_t payload_len) {
    if (strncmp(uri, "mqtt://", 7) == 0 || strncmp(uri, "ws://", 5) == 0) {
        size_t rl = 2 + strlen(path) + 2 + payload_len;      /* tópico + packet id + payload */
        size_t publish = 1 + varint_len(rl) + rl;
        size_t puback = 4;
        if (uri[0] == 'w') {                                   /* frames WebSocket */
            publish += 2 + (publish < 126 ? 0 : 2) + 4;       /* cliente -> servidor: com máscara */
            puback += 2;
        }
        return publish + puback;
    }
    /* CoAP: cabeçalho 4 + token 4 + Uri-Path + Content-Format + 0xFF + payload; ACK = 4 + token 4 */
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

/* Pino marcador para a PPK2 (entrada digital D0): alto desde o envio até à última confirmação,
 * para medir a energia de cada entrega no perfil de consumo. */
static void marker(bool on) {
#ifdef PIN_PPK_MARKER
    if (on != s_marker) gpio_set_level(PIN_PPK_MARKER, on);
#endif
    s_marker = on;
}

static void stats_report(const char *why) {
    const link_stats_t *st = &s_stats;
    uint32_t n = st->sent ? st->sent : 1;
    ESP_LOGI(TAG, "RF16 [%s] %s: delivered=%lu sent=%lu resent=%lu lost=%lu | per reading: payload %lu B, "
             "protocol %lu B (send+ack, no IP) | restore: n=%lu last=%lu ms avg=%lu ms max=%lu ms",
             s_uri[0] ? s_uri : "-", why,
             (unsigned long)st->delivered, (unsigned long)st->sent, (unsigned long)st->resent,
             (unsigned long)st->lost,
             (unsigned long)(st->payload_bytes / n), (unsigned long)(st->message_bytes / n),
             (unsigned long)st->restores, (unsigned long)st->restore_ms_last,
             (unsigned long)(st->restores ? st->restore_ms_sum / st->restores : 0),
             (unsigned long)st->restore_ms_max);
}

static void stats_reset(void) {
    memset(&s_stats, 0, sizeof(s_stats));
    s_delivered_at_last_report = 0;
    s_down_since_ms = 0;
    s_lost_pending = 0;
}

static uint32_t now_ms(void) {
    uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000);
    return ms ? ms : 1;                         /* 0 está reservado para "ligado" */
}

/* Nome para os logs: distingue as variantes do mesmo transporte pelo esquema do URI */
static const char *label_for(const char *uri) {
    if (strncmp(uri, "coaps://", 8) == 0) return "CoAPS";
    if (strncmp(uri, "coap://", 7) == 0)  return "CoAP";
    if (strncmp(uri, "ws://", 5) == 0)    return "MQTT/WS";
    if (strncmp(uri, "mqtt://", 7) == 0)  return "MQTT";
    return "?";
}

static int publish_sample(const sensor_sample_t *sample) {
    char topic[96];
    make_path(topic, sizeof(topic), "data");

    char *payload = build_telemetry_payload(sample);
    if (!payload) return -1;

    size_t payload_len = strlen(payload);
    marker(true);
    system_status_set(SYS_STATUS_TX_ACTIVE);       /* pulso amarelo por transmissão (RF3) */
    int msg_id = s_transport->send(topic, payload, payload_len);
    system_status_clear(SYS_STATUS_TX_ACTIVE);     /* o latch do LED mantém-no >= 300 ms */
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

/* RF7': eco do estado corrente da configuração (sem segredos) */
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

/* ------------------------------------ entrega ---------------------------------------------- */

static void reset_inflight(void) {
    int dropped;
    while (xQueueReceive(s_ack_queue, &dropped, 0) == pdTRUE) {
    }
    s_inflight_count = 0;
    s_have_last_sent = false;
    marker(false);
}

static void process_acks(void) {
    uint32_t lost = s_lost_pending;             /* envios sem confirmação vistos pelos callbacks */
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
        return;                                     /* mantém as entradas: tenta no próximo ciclo */
    }
    ESP_LOGI(TAG, "Delivered up to seq %lu (%lu pending)",
             (unsigned long)ack_seq, (unsigned long)storage_get_pending_count());

    memmove(s_inflight, s_inflight + done, (s_inflight_count - done) * sizeof(inflight_t));
    s_inflight_count -= done;

    s_stats.delivered += done;
    if (s_inflight_count == 0) marker(false);

    /* Restabelecimento = da perda detetada até à 1.ª entrega confirmada depois dela (igual nos 3) */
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

/* ------------------------------- RF13: troca de transporte --------------------------------- */

static const transport_callbacks_t s_callbacks;

static const transport_t *transport_for(const char *uri) {
    for (size_t i = 0; i < sizeof(s_transports) / sizeof(s_transports[0]); i++) {
        if (s_transports[i]->handles(uri)) return s_transports[i];
    }
    return NULL;
}

static uint32_t current_psk_hash(void) {
    char id[65] = "", key[65] = "";
    config_get_coap_psk(id, sizeof(id), key, sizeof(key));
    uint32_t h = 5381;                              /* djb2: só para detetar mudanças */
    for (const char *p = id; *p; p++) h = h * 33u + (uint8_t)*p;
    h = h * 33u + 0xFFu;
    for (const char *p = key; *p; p++) h = h * 33u + (uint8_t)*p;
    memset(key, 0, sizeof(key));
    return h;
}

/**
 * Aplica o URI da configuração. Se mudou: pára o transporte atual (síncrono), esquece os envios
 * sem confirmação e arranca o novo. Os registos pendentes estão no cartão, por isso nada se perde:
 * os que estavam em voo são reenviados pelo novo transporte (at-least-once, dedupe por seq).
 */
static void apply_transport_config(void) {
    char uri[URI_MAX_LEN] = "";
    config_get_telemetry_uri(uri, sizeof(uri));
    uint32_t psk_hash = current_psk_hash();
    if (s_transport != NULL && strcmp(uri, s_uri) == 0 && psk_hash == s_psk_hash) return;

    const transport_t *next = transport_for(uri);
    if (s_transport != NULL) {
        ESP_LOGI(TAG, "Telemetry URI changed: stopping %s", label_for(s_uri));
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

/* RF14: a leitura mais recente vai para o transporte (CoAP: notifica os observadores).
 * Independente do servidor de telemetria estar ligado. */
static void forward_live(void) {
    sensor_sample_t sample;
    bool have = false;
    while (s_live_queue && xQueueReceive(s_live_queue, &sample, 0) == pdTRUE) {
        have = true;                                /* fica só a mais recente */
    }
    if (!have || s_transport == NULL || s_transport->live == NULL) return;
    char *json = build_telemetry_payload(&sample);
    if (json) {
        s_transport->live(json, strlen(json));
        cJSON_free(json);
    }
}

/* ------------------------------------- tarefa ---------------------------------------------- */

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

/* -------------------------------- callbacks do transporte ---------------------------------- */

static void on_connected(void) {
    s_broker_connected = true;
    s_epoch++;
    s_echo_pending = true;                          /* cada ligação começa com o eco (RF7') */
    system_status_set(SYS_STATUS_SERVER_UP);
    ESP_LOGI(TAG, "Connected to telemetry server");
    oplog_log(OPLOG_LEVEL_INFO, OPLOG_TELEMETRY_CONNECTED, "Telemetry server connected");
    config_network_confirmed();                     /* termina um ensaio de rede em curso */
    xTaskNotifyGive(s_task);
}

static void on_disconnected(void) {
    bool was_connected = s_broker_connected;
    s_broker_connected = false;
    system_status_clear(SYS_STATUS_SERVER_UP | SYS_STATUS_TX_ACTIVE);
    if (was_connected) {
        if (s_down_since_ms == 0) s_down_since_ms = now_ms();   /* RF16 */
        ESP_LOGW(TAG, "Disconnected from telemetry server");
        oplog_log(OPLOG_LEVEL_WARN, OPLOG_TELEMETRY_DISCONNECTED, "Telemetry server disconnected");
    }
}

static void on_delivered(int id) {
    if (id == s_echo_id) {                          /* o eco não está na fila do cartão */
        s_echo_id = -1;
        return;
    }
    if (xQueueSend(s_ack_queue, &id, 0) != pdTRUE) {
        s_epoch++;
    }
    xTaskNotifyGive(s_task);
}

static void on_lost(int id) {
    if (id == s_echo_id) {
        s_echo_id = -1;
        s_echo_pending = true;                      /* reenvia o eco na próxima ligação/ciclo */
        return;
    }
    ESP_LOGW(TAG, "id %d not confirmed: resending from the cursor", id);
    s_lost_pending++;                               /* RF16 */
    s_epoch++;
    xTaskNotifyGive(s_task);
}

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

/* CONFIG_CHANGED: pode ter mudado o URI (RF13); ambos os eventos pedem eco (RF7') */
static void on_config_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg; (void)base; (void)data;
    if (id == CONFIG_EVENT_CHANGED) s_reconfigure = true;
    s_echo_pending = true;
    if (s_task) xTaskNotifyGive(s_task);
}

esp_err_t telemetry_start(QueueHandle_t live_queue) {
    s_live_queue = live_queue;
#ifdef PIN_PPK_MARKER
    gpio_config_t io = { .pin_bit_mask = 1ULL << PIN_PPK_MARKER, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&io);
    gpio_set_level(PIN_PPK_MARKER, 0);
#endif
    s_ack_queue = xQueueCreate(ACK_QUEUE_LEN, sizeof(int));
    if (!s_ack_queue) return ESP_ERR_NO_MEM;

    /* A tarefa arranca sempre: sem URI válido fica à espera de configuração (BLE ou ficheiro) */
    if (xTaskCreate(telemetry_task, "telemetry_task", 6144, NULL, 4, &s_task) != pdPASS) return ESP_FAIL;

    esp_err_t err = storage_set_pending_listener(s_task);
    if (err != ESP_OK) return err;
    return esp_event_handler_register(CONFIG_EVENT, ESP_EVENT_ANY_ID, on_config_event, NULL);
}
