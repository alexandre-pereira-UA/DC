#include "transport.h"
#include "system_status.h"
#include "config.h"
#include "cJSON.h"

#include "coap3/coap.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static const char *TAG = "COAP_TRANSPORT";

#define COAP_PORT_NUM           5683
#define COAPS_PORT_NUM          5684
#define IO_WAIT_MS              200
#define SEND_QUEUE_LEN          8
#define RETRY_AFTER_MS          10000
#define SYNC_WAIT_MS            15000
#define STALL_MS                120000
#define HANDSHAKE_TIMEOUT_MS    30000  
#define STOP_WAIT_MS            3000
#define PATH_MAX_LEN            64
#define HOST_MAX_LEN            64
#define PSK_MAX_LEN             65
#define IDLE_WAIT_MS            2000   
#define LIVE_QUEUE_LEN          2
#define LIVE_MAX_LEN            384
#define PSK_HINT                "econode"

typedef struct {
    int     id;
    char    path[PATH_MAX_LEN];
    char   *payload;
    size_t  len;
} coap_tx_t;

static const transport_callbacks_t *s_cb = NULL;
static QueueHandle_t s_tx_queue = NULL;
static TaskHandle_t s_io_task = NULL;
static SemaphoreHandle_t s_stopped = NULL;
static volatile bool s_stop_req = false;
static QueueHandle_t s_live_queue = NULL;          
static char s_host[HOST_MAX_LEN];
static uint16_t s_port = COAP_PORT_NUM;
static bool s_secure = false;                       
static char s_psk_identity[PSK_MAX_LEN];
static char s_psk_key[PSK_MAX_LEN];                 

static volatile bool s_wifi_up = false;
static volatile int s_next_id = 1;
static volatile int64_t s_wifi_up_since_us = 0;

static coap_context_t *s_ctx = NULL;
static coap_session_t *s_session = NULL;
static bool s_reachable = false;
static coap_mid_t s_probe_mid = COAP_INVALID_MID;   
static bool s_dtls_up = false;
static bool s_drop_session = false;                 
static int64_t s_session_opened_us = 0;
static int64_t s_retry_at_us = 0;
static bool s_lib_synced = false;
static bool s_closing = false;
static unsigned s_waiting = 0;
static int64_t s_last_progress_us = 0;
static coap_resource_t *s_res_data = NULL;          
static char s_live_json[LIVE_MAX_LEN] = "";
static size_t s_live_len = 0;

// Verifica se o endereço usa CoAP ou CoAPS.
static bool coap_handles(const char *uri) {
    return uri && (strncmp(uri, "coap://", 7) == 0 || strncmp(uri, "coaps://", 8) == 0);
}

// Lê o servidor e a porta a partir do endereço.
static bool parse_uri(const char *uri) {
    s_secure = (strncmp(uri, "coaps://", 8) == 0);
    const char *p = uri + (s_secure ? 8 : 7);
    size_t n = strcspn(p, ":/");
    if (n == 0 || n >= sizeof(s_host)) return false;
    memcpy(s_host, p, n);
    s_host[n] = '\0';
    s_port = s_secure ? COAPS_PORT_NUM : COAP_PORT_NUM;
    if (p[n] == ':') {
        long port = strtol(p + n + 1, NULL, 10);
        if (port <= 0 || port > 65535) return false;
        s_port = (uint16_t)port;
    }
    return true;
}

// Converte o identificador da mensagem recebido no token.
static int token_to_id(coap_bin_const_t token) {
    if (token.length != 4) return -1;
    return (int)(((uint32_t)token.s[0] << 24) | ((uint32_t)token.s[1] << 16) |
                 ((uint32_t)token.s[2] << 8) | (uint32_t)token.s[3]);
}

// Marca o servidor como indisponível e define quando tentar de novo.
static void mark_unreachable(void) {
    s_retry_at_us = esp_timer_get_time() + (int64_t)RETRY_AFTER_MS * 1000;
    if (s_reachable) {
        s_reachable = false;
        s_cb->on_disconnected();
    }
}

// Trata a resposta do servidor a uma mensagem enviada.
static coap_response_t on_response(coap_session_t *session, const coap_pdu_t *sent,
                                   const coap_pdu_t *received, const coap_mid_t mid) {
    (void)sent; (void)mid;
    if (session != s_session) return COAP_RESPONSE_OK;
    int id = token_to_id(coap_pdu_get_token(received));
    unsigned code = (unsigned)coap_pdu_get_code(received);
    if (id <= 0 || code == COAP_EMPTY_CODE) return COAP_RESPONSE_OK;

    if (s_waiting > 0) s_waiting--;
    s_last_progress_us = esp_timer_get_time();

    if (COAP_RESPONSE_CLASS(code) == 2) {
        s_cb->on_delivered(id);
    } else {
        ESP_LOGW(TAG, "id %d rejected by server: %u.%02u", id, code >> 5, code & 0x1F);
        s_cb->on_lost(id);
        mark_unreachable();
    }
    return COAP_RESPONSE_OK;
}

// Marca o servidor como disponível após uma resposta ao teste.
static void probe_answered(void) {
    s_probe_mid = COAP_INVALID_MID;
    if (!s_reachable) {
        s_reachable = true;
        s_cb->on_connected();
    }
}

// Trata a resposta ao teste de ligação CoAP.
static void on_pong(coap_session_t *session, const coap_pdu_t *received, const coap_mid_t mid) {
    (void)received;
    if (session == s_session && s_probe_mid != COAP_INVALID_MID && mid == s_probe_mid) probe_answered();
}

// Trata mensagens não confirmadas pelo servidor.
static void on_nack(coap_session_t *session, const coap_pdu_t *sent,const coap_nack_reason_t reason, const coap_mid_t mid) {


    if (session != s_session) return;
    if (s_probe_mid != COAP_INVALID_MID && mid == s_probe_mid) {
        s_probe_mid = COAP_INVALID_MID;
        if (reason == COAP_NACK_RST) {              
            probe_answered();
            return;
        }
        if (s_closing) return;
        ESP_LOGW(TAG, "No answer to CoAP ping from %s:%u (reason %d)", s_host, (unsigned)s_port, (int)reason);
        mark_unreachable();
        s_drop_session = true;
        return;
    }
    if (session != s_session) return;
    if (s_waiting > 0) s_waiting--;
    s_last_progress_us = esp_timer_get_time();
    int id = sent ? token_to_id(coap_pdu_get_token(sent)) : -1;
    s_cb->on_lost(id);
    if (s_closing) return;
    ESP_LOGW(TAG, "id %d not confirmed (reason %d)", id, (int)reason);
    mark_unreachable();
    s_drop_session = true;                           
}

// Trata eventos de segurança da ligação CoAP.
static int on_event(coap_session_t *session, const coap_event_t event) {
    if (session != s_session) return 0;
    switch (event) {
        case COAP_EVENT_DTLS_ERROR:
        case COAP_EVENT_DTLS_CLOSED:
            if (!s_closing) {
                ESP_LOGW(TAG, "DTLS %s: check the server and the PSK",
                         event == COAP_EVENT_DTLS_ERROR ? "error" : "closed");
                s_dtls_up = false;
                mark_unreachable();
                s_drop_session = true;
            }
            break;
        default:
            break;
    }
    return 0;
}

// Abre uma ligação com o servidor CoAP.
static void open_session(void) {
    coap_str_const_t host = { .length = strlen(s_host), .s = (const uint8_t *)s_host };
    coap_addr_info_t *info = coap_resolve_address_info(&host, s_port, s_port, s_port, s_port, 0,
                                                       s_secure ? COAP_URI_SCHEME_COAPS_BIT : COAP_URI_SCHEME_COAP_BIT,
                                                       COAP_RESOLVE_TYPE_REMOTE);
    if (info == NULL) {
        ESP_LOGW(TAG, "Cannot resolve %s", s_host);
        s_retry_at_us = esp_timer_get_time() + (int64_t)RETRY_AFTER_MS * 1000;
        return;
    }

    if (s_secure) {
        coap_dtls_cpsk_t psk;
        memset(&psk, 0, sizeof(psk));
        psk.version = COAP_DTLS_CPSK_SETUP_VERSION;
        psk.client_sni = NULL;                      
        psk.psk_info.identity.s = (const uint8_t *)s_psk_identity;
        psk.psk_info.identity.length = strlen(s_psk_identity);
        psk.psk_info.key.s = (const uint8_t *)s_psk_key;
        psk.psk_info.key.length = strlen(s_psk_key);
        s_session = coap_new_client_session_psk2(s_ctx, NULL, &info->addr, COAP_PROTO_DTLS, &psk);
    } else {
        s_session = coap_new_client_session(s_ctx, NULL, &info->addr, COAP_PROTO_UDP);
    }
    coap_free_address_info(info);
    if (s_session == NULL) {
        ESP_LOGE(TAG, "Cannot create CoAP%s session", s_secure ? "S" : "");
        s_retry_at_us = esp_timer_get_time() + (int64_t)RETRY_AFTER_MS * 1000;
        return;
    }
    coap_session_set_ack_timeout(s_session, (coap_fixed_point_t){ 2, 0 });
    coap_session_set_max_retransmit(s_session, 4);
    s_dtls_up = false;
    s_probe_mid = COAP_INVALID_MID;
    s_session_opened_us = esp_timer_get_time();
    s_retry_at_us = 0;
    ESP_LOGI(TAG, "CoAP%s session to %s:%u", s_secure ? "S (DTLS-PSK)" : "", s_host, (unsigned)s_port);
}

// Fecha a ligação atual com o servidor.
static void close_session(void) {
    if (s_session) {
        s_closing = true;
        coap_session_release(s_session);
        s_session = NULL;
        s_closing = false;
    }
    s_dtls_up = false;
    s_probe_mid = COAP_INVALID_MID;
    if (s_reachable) {
        s_reachable = false;
        s_cb->on_disconnected();
    }
}

// Divide o caminho em partes para criar as opções CoAP.
static void add_path(coap_optlist_t **opts, const char *path) {
    const char *p = path;
    while (*p) {
        while (*p == '/') p++;
        size_t n = strcspn(p, "/");
        if (n > 0) {
            coap_insert_optlist(opts, coap_new_optlist(COAP_OPTION_URI_PATH, n, (const uint8_t *)p));
        }
        p += n;
    }
}

// Envia agora uma mensagem pela ligação CoAP.
static bool send_now(const coap_tx_t *tx) {
    coap_pdu_t *pdu = coap_pdu_init(COAP_MESSAGE_CON, COAP_REQUEST_CODE_POST,
                                    coap_new_message_id(s_session),
                                    coap_session_max_pdu_size(s_session));
    if (pdu == NULL) return false;

    uint8_t token[4] = { (uint8_t)(tx->id >> 24), (uint8_t)(tx->id >> 16),
                         (uint8_t)(tx->id >> 8), (uint8_t)tx->id };
    coap_add_token(pdu, sizeof(token), token);

    coap_optlist_t *opts = NULL;
    uint8_t fmt[4];
    add_path(&opts, tx->path);
    coap_insert_optlist(&opts, coap_new_optlist(COAP_OPTION_CONTENT_FORMAT,
                        coap_encode_var_safe(fmt, sizeof(fmt), COAP_MEDIATYPE_APPLICATION_JSON), fmt));
    coap_add_optlist_pdu(pdu, &opts);
    coap_delete_optlist(opts);

    coap_add_data(pdu, tx->len, (const uint8_t *)tx->payload);
    return coap_send(s_session, pdu) != COAP_INVALID_MID;
}


// Responde a pedidos com a medição mais recente.
static void hnd_get_data(coap_resource_t *resource, coap_session_t *session, const coap_pdu_t *request,
                         const coap_string_t *query, coap_pdu_t *response) {
    if (s_live_len == 0) {
        coap_pdu_set_code(response, COAP_RESPONSE_CODE(503));   
        return;
    }
    coap_pdu_set_code(response, COAP_RESPONSE_CODE(205));
    coap_add_data_large_response(resource, session, request, response, query,
                                 COAP_MEDIATYPE_APPLICATION_JSON, -1, 0,
                                 s_live_len, (const uint8_t *)s_live_json, NULL, NULL);
}

// Liberta a configuração enviada como resposta.
static void release_echo(coap_session_t *session, void *app_ptr) {
    (void)session;
    cJSON_free(app_ptr);
}

// Devolve a configuração atual em resposta a um pedido.
static void hnd_get_config(coap_resource_t *resource, coap_session_t *session, const coap_pdu_t *request,
                           const coap_string_t *query, coap_pdu_t *response) {
    char *echo = config_build_echo();
    if (echo == NULL) {
        coap_pdu_set_code(response, COAP_RESPONSE_CODE(500));
        return;
    }
    coap_pdu_set_code(response, COAP_RESPONSE_CODE(205));
    coap_add_data_large_response(resource, session, request, response, query,
                                 COAP_MEDIATYPE_APPLICATION_JSON, -1, 0,
                                 strlen(echo), (const uint8_t *)echo, release_echo, echo);
}


// Recebe uma configuração enviada pelo servidor.
static void hnd_put_config(coap_resource_t *resource, coap_session_t *session, const coap_pdu_t *request,
                           const coap_string_t *query, coap_pdu_t *response) {
    (void)resource; (void)session; (void)query;
    size_t len = 0;
    const uint8_t *data = NULL;
    if (!coap_get_data(request, &len, &data) || len == 0) {
        coap_pdu_set_code(response, COAP_RESPONSE_CODE(400));
        return;
    }
    s_cb->on_command((const char *)data, len);
    coap_pdu_set_code(response, COAP_RESPONSE_CODE(204));
}

// Cria um endereço CoAP e define as ações para os pedidos.
static void add_resource(const char *path, int flags, coap_resource_t **out,
                         coap_method_handler_t get, coap_method_handler_t put) {
    coap_resource_t *r = coap_resource_init(coap_new_str_const((const uint8_t *)path, strlen(path)),
                                            flags | COAP_RESOURCE_FLAGS_RELEASE_URI);
    if (r == NULL) return;
    if (get) coap_register_request_handler(r, COAP_REQUEST_GET, get);
    if (put) coap_register_request_handler(r, COAP_REQUEST_PUT, put);
    coap_add_resource(s_ctx, r);
    if (out) *out = r;
}

// Inicia o servidor CoAP e cria os endereços de dados e configuração.
static void server_start(void) {
    if (s_secure) {
        coap_dtls_spsk_t spsk;
        memset(&spsk, 0, sizeof(spsk));
        spsk.version = COAP_DTLS_SPSK_SETUP_VERSION;
        spsk.psk_info.hint.s = (const uint8_t *)PSK_HINT;
        spsk.psk_info.hint.length = strlen(PSK_HINT);
        spsk.psk_info.key.s = (const uint8_t *)s_psk_key;
        spsk.psk_info.key.length = strlen(s_psk_key);
        if (!coap_context_set_psk2(s_ctx, &spsk)) {
            ESP_LOGE(TAG, "Cannot set the server PSK: CoAP server disabled");
            return;
        }
    }

    coap_str_const_t any = { .length = 7, .s = (const uint8_t *)"0.0.0.0" };
    coap_addr_info_t *info = coap_resolve_address_info(&any, COAP_PORT_NUM, COAPS_PORT_NUM, 0, 0, 0,
                                                       s_secure ? COAP_URI_SCHEME_COAPS_BIT : COAP_URI_SCHEME_COAP_BIT,
                                                       COAP_RESOLVE_TYPE_LOCAL);
    bool listening = false;
    for (coap_addr_info_t *i = info; i != NULL; i = i->next) {
        if (coap_new_endpoint(s_ctx, &i->addr, i->proto) != NULL) listening = true;
    }
    coap_free_address_info(info);
    if (!listening) {
        ESP_LOGW(TAG, "Cannot open the CoAP server port: no observable resource");
        return;
    }

    char base[64] = "";
    config_get_telemetry_topic(base, sizeof(base));         
    size_t n = strlen(base);
    while (n > 0 && base[n - 1] == '/') base[--n] = '\0';

    char path[96];
    snprintf(path, sizeof(path), "%s/data", base);
    add_resource(path, COAP_RESOURCE_FLAGS_NOTIFY_CON, &s_res_data, hnd_get_data, NULL);
    if (s_res_data) coap_resource_set_get_observable(s_res_data, 1);
    snprintf(path, sizeof(path), "%s/config", base);
    add_resource(path, 0, NULL, hnd_get_config, hnd_put_config);

    ESP_LOGI(TAG, "CoAP%s server on udp/%u: /%s/data (observable), /%s/config",
             s_secure ? "S" : "", (unsigned)(s_secure ? COAPS_PORT_NUM : COAP_PORT_NUM), base, base);
}

// Inicia a biblioteca CoAP e prepara os seus eventos.
static bool lib_start(bool synced) {
    coap_startup();
    if (s_secure && !coap_dtls_is_supported()) {
        ESP_LOGE(TAG, "libcoap built without DTLS: enable CONFIG_COAP_MBEDTLS_PSK");
        coap_cleanup();
        return false;
    }
    s_ctx = coap_new_context(NULL);
    if (s_ctx == NULL) {
        ESP_LOGE(TAG, "Cannot create CoAP context");
        coap_cleanup();
        return false;
    }
    coap_register_response_handler(s_ctx, on_response);
    coap_register_nack_handler(s_ctx, on_nack);
    coap_register_pong_handler(s_ctx, on_pong);
    coap_register_event_handler(s_ctx, on_event);
    server_start();
    s_lib_synced = synced;
    s_waiting = 0;
    return true;
}

// Fecha a ligação e liberta os recursos CoAP.
static void lib_stop(void) {
    close_session();
    s_closing = true;
    if (s_ctx) {
        coap_free_context(s_ctx);                   
        s_ctx = NULL;
    }
    s_res_data = NULL;
    coap_cleanup();
    s_closing = false;
    s_waiting = 0;
}

// Gere a ligação CoAP, os envios e as respostas.
static void coap_io_task(void *arg) {
    (void)arg;
    while (!s_stop_req) {
        bool synced = (system_status_get() & SYS_STATUS_TIME_SYNCED) != 0;
        int64_t now = esp_timer_get_time();
        bool sync_wait_over = (now - s_wifi_up_since_us) >= (int64_t)SYNC_WAIT_MS * 1000;

        if (s_ctx == NULL) {
            if (s_wifi_up && (synced || sync_wait_over) && !lib_start(synced)) {
                ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(RETRY_AFTER_MS));
                continue;
            }
        } else if (!s_lib_synced && synced) {
            ESP_LOGI(TAG, "Clock synchronised: restarting CoAP");    
            lib_stop();
            continue;
        } else if (s_waiting > 0 && now - s_last_progress_us > (int64_t)STALL_MS * 1000) {
            ESP_LOGW(TAG, "No response nor NACK for %d s: restarting CoAP", STALL_MS / 1000);
            lib_stop();
            continue;
        }

        if (s_drop_session) {
            s_drop_session = false;
            close_session();
        }
  
        if (s_secure && s_session && !s_dtls_up &&
            coap_session_get_state(s_session) == COAP_SESSION_STATE_ESTABLISHED) {
            ESP_LOGI(TAG, "DTLS handshake done (PSK identity '%s')", s_psk_identity);
            s_dtls_up = true;
        }
        if (s_secure && s_session && !s_dtls_up &&
            now - s_session_opened_us > (int64_t)HANDSHAKE_TIMEOUT_MS * 1000) {
            ESP_LOGW(TAG, "DTLS handshake timed out");
            close_session();
            s_retry_at_us = now + (int64_t)RETRY_AFTER_MS * 1000;
        }

        if (s_ctx != NULL) {
            if (s_wifi_up && s_session == NULL && now >= s_retry_at_us) {
                open_session();
            } else if (!s_wifi_up && s_session != NULL) {
                close_session();
            }
        }

        bool ready = s_session && (!s_secure || s_dtls_up);
        if (ready && !s_reachable && s_probe_mid == COAP_INVALID_MID && esp_timer_get_time() >= s_retry_at_us) {
            s_probe_mid = coap_session_send_ping(s_session);
            if (s_probe_mid == COAP_INVALID_MID) {
                s_retry_at_us = esp_timer_get_time() + (int64_t)RETRY_AFTER_MS * 1000;
            } else {
                ESP_LOGI(TAG, "CoAP ping to %s:%u, waiting for the server", s_host, (unsigned)s_port);
            }
        }

        coap_tx_t tx;
        while (xQueueReceive(s_tx_queue, &tx, 0) == pdTRUE) {
            bool ok = s_session && s_reachable && send_now(&tx);
            free(tx.payload);
            if (ok) {
                if (s_waiting++ == 0) s_last_progress_us = esp_timer_get_time();
            } else {
                s_cb->on_lost(tx.id);
            }
        }

        char *live;
        while (xQueueReceive(s_live_queue, &live, 0) == pdTRUE) {
            size_t len = strlen(live);
            if (len < sizeof(s_live_json)) {
                memcpy(s_live_json, live, len + 1);
                s_live_len = len;
                if (s_res_data) coap_resource_notify_observers(s_res_data, NULL);
            }
            free(live);
        }

        if (s_ctx && s_wifi_up) {
            bool busy = s_waiting > 0 || uxQueueMessagesWaiting(s_tx_queue) > 0 ||(s_reachable && system_status_get_pending() > 0);   
            coap_io_process(s_ctx, busy ? IO_WAIT_MS : IDLE_WAIT_MS);
        } else if (s_wifi_up) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
        } else {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(RETRY_AFTER_MS));
        }
    }

    if (s_ctx) lib_stop();
    else close_session();
    coap_tx_t tx;
    while (xQueueReceive(s_tx_queue, &tx, 0) == pdTRUE) free(tx.payload);
    char *live;
    while (xQueueReceive(s_live_queue, &live, 0) == pdTRUE) free(live);
    s_io_task = NULL;
    xSemaphoreGive(s_stopped);
    vTaskDelete(NULL);
}

// Avisa a tarefa CoAP quando o Wi-Fi fica ligado.
static void on_got_ip(void *arg, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)arg; (void)base; (void)event_id; (void)event_data;
    s_wifi_up_since_us = esp_timer_get_time();
    s_wifi_up = true;
    if (s_io_task) xTaskNotifyGive(s_io_task);
}

// Avisa a tarefa CoAP quando o Wi-Fi é desligado.
static void on_wifi_lost(void *arg, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)arg; (void)base; (void)event_id; (void)event_data;
    s_wifi_up = false;
    if (s_io_task) xTaskNotifyGive(s_io_task);
}

// Prepara as filas e inicia a ligação CoAP.
static esp_err_t coap_start(const char *uri, const char *cmd_path, const transport_callbacks_t *cb) {
    (void)cmd_path;                                  
    if (!coap_handles(uri) || cb == NULL || !parse_uri(uri)) return ESP_ERR_INVALID_ARG;
    if (s_io_task != NULL) return ESP_ERR_INVALID_STATE;
    s_cb = cb;

    if (s_secure) {
        config_get_coap_psk(s_psk_identity, sizeof(s_psk_identity), s_psk_key, sizeof(s_psk_key));
        if (s_psk_identity[0] == '\0' || s_psk_key[0] == '\0') {
            ESP_LOGE(TAG, "coaps:// without coap_psk_identity/coap_psk_key in config");
            return ESP_ERR_INVALID_ARG;
        }
    }

    if (s_stopped == NULL) s_stopped = xSemaphoreCreateBinary();
    s_tx_queue = xQueueCreate(SEND_QUEUE_LEN, sizeof(coap_tx_t));
    s_live_queue = xQueueCreate(LIVE_QUEUE_LEN, sizeof(char *));
    if (s_tx_queue == NULL || s_live_queue == NULL || s_stopped == NULL) return ESP_ERR_NO_MEM;

    esp_err_t err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip, NULL);
    if (err != ESP_OK) return err;
    err = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_wifi_lost, NULL);
    if (err != ESP_OK) return err;
    s_wifi_up = (system_status_get() & SYS_STATUS_WIFI_UP) != 0;
    s_wifi_up_since_us = esp_timer_get_time();
    s_stop_req = false;
    s_reachable = false;
    s_drop_session = false;
    s_retry_at_us = 0;

    if (xTaskCreate(coap_io_task, "coap_io_task", 8192, NULL, 4, &s_io_task) != pdPASS) return ESP_FAIL;
    ESP_LOGI(TAG, "%s transport started (%s)", s_secure ? "CoAPS" : "CoAP", uri);
    return ESP_OK;
}

// Para a tarefa CoAP e liberta as filas e credenciais.
static void coap_stop(void) {
    esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip);
    esp_event_handler_unregister(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_wifi_lost);
    s_wifi_up = false;
    if (s_io_task) {
        s_stop_req = true;
        xTaskNotifyGive(s_io_task);
        if (xSemaphoreTake(s_stopped, pdMS_TO_TICKS(STOP_WAIT_MS)) != pdTRUE) {
            ESP_LOGE(TAG, "CoAP task did not stop in time");
            return;                                  
        }
    }
    if (s_tx_queue) {
        vQueueDelete(s_tx_queue);
        s_tx_queue = NULL;
    }
    if (s_live_queue) {
        vQueueDelete(s_live_queue);
        s_live_queue = NULL;
    }
    memset(s_psk_key, 0, sizeof(s_psk_key));
    memset(s_psk_identity, 0, sizeof(s_psk_identity));
    ESP_LOGI(TAG, "%s transport stopped", s_secure ? "CoAPS" : "CoAP");
}

// Coloca uma mensagem na fila para ser enviada pelo CoAP.
static int coap_send_record(const char *path, const char *payload, size_t len) {
    if (s_tx_queue == NULL || strlen(path) >= PATH_MAX_LEN) return -1;
    coap_tx_t tx = { .len = len };
    tx.payload = malloc(len);
    if (tx.payload == NULL) return -1;
    memcpy(tx.payload, payload, len);
    snprintf(tx.path, sizeof(tx.path), "%s", path);

    int id = s_next_id++;
    if (s_next_id <= 0) s_next_id = 1;
    tx.id = id;
    if (xQueueSend(s_tx_queue, &tx, 0) != pdTRUE) {
        free(tx.payload);
        return -1;
    }
    if (s_io_task) xTaskNotifyGive(s_io_task);       
    return id;
}

// Guarda a medição mais recente para os observadores CoAP.
static void coap_live(const char *payload, size_t len) {
    if (s_live_queue == NULL || len >= LIVE_MAX_LEN) return;
    char *copy = malloc(len + 1);
    if (copy == NULL) return;
    memcpy(copy, payload, len);
    copy[len] = '\0';
    if (xQueueSend(s_live_queue, &copy, 0) != pdTRUE) {
        char *old;
        if (xQueueReceive(s_live_queue, &old, 0) == pdTRUE) free(old);   
        if (xQueueSend(s_live_queue, &copy, 0) != pdTRUE) free(copy);
    }
    if (s_io_task) xTaskNotifyGive(s_io_task);
}

const transport_t transport_coap = {
    .name = "CoAP",
    .handles = coap_handles,
    .start = coap_start,
    .stop = coap_stop,
    .send = coap_send_record,
    .live = coap_live,
};
