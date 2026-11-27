#include "transport.h"
#include "system_status.h"

#include "coap3/coap.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/*
 * RF12: telemetry over CoAP (coap://; coaps:// with DTLS-PSK comes with RF15).
 * Each record is a confirmable POST (CON). It is delivered only when the response to that CON
 * arrives (piggybacked in the ACK, normally 2.04 Changed): RF5' for CoAP. If libcoap gives up
 * after its retransmissions (NACK), the record is reported lost and stays pending on the SD.
 *
 * libcoap is not thread-safe: every libcoap call runs in coap_io_task. send() only queues a
 * copy of the payload for that task (the same split as esp-mqtt, which has its own task).
 *
 * libcoap times its retransmissions with the wall clock (CLOCK_REALTIME, coap_time.c) and fixes
 * its clock origin in coap_startup(). The SNTP sync makes that clock jump from 1970 to the real
 * date; timers created before the jump stop working (seen: CONs never retransmitted nor
 * NACKed, telemetry stuck with TX_ACTIVE on). So libcoap itself (coap_startup + context) is
 * started only after the sync, and fully restarted if the sync arrives later. As a safety net,
 * if a CON gets neither response nor NACK within STALL_MS, libcoap is restarted too.
 */

static const char *TAG = "COAP_TRANSPORT";

#define COAP_DEFAULT_PORT_NUM   5683
#define IO_WAIT_MS              200     /* coap_io_process() timeout: also the send latency */
#define SEND_QUEUE_LEN          8
#define RETRY_AFTER_MS          10000   /* server unreachable: try again after this */
#define SYNC_WAIT_MS            15000   /* wait this long for SNTP before starting libcoap */
#define STALL_MS                120000  /* > MAX_TRANSMIT_WAIT (93 s): no answer at all = stuck */
#define PATH_MAX_LEN            64
#define HOST_MAX_LEN            64

typedef struct {
    int     id;                         /* our token: comes back in the response */
    char    path[PATH_MAX_LEN];         /* Uri-Path, e.g. econode/1036/data */
    char   *payload;                    /* malloc'd copy, freed by coap_io_task */
    size_t  len;
} coap_tx_t;

static const transport_callbacks_t *s_cb = NULL;
static QueueHandle_t s_tx_queue = NULL;
static TaskHandle_t s_io_task = NULL;
static char s_host[HOST_MAX_LEN];
static uint16_t s_port = COAP_DEFAULT_PORT_NUM;
static volatile bool s_wifi_up = false;
static volatile int s_next_id = 1;
static volatile int64_t s_wifi_up_since_us = 0;

/* coap_io_task only */
static coap_context_t *s_ctx = NULL;
static coap_session_t *s_session = NULL;
static bool s_reachable = false;
static int64_t s_retry_at_us = 0;
static bool s_lib_synced = false;                   /* libcoap started with the clock already set */
static bool s_closing = false;                      /* NACKs caused by our own close/reset */
static unsigned s_waiting = 0;                      /* CONs sent, without response or NACK yet */
static int64_t s_last_progress_us = 0;

/* ---------- URI ---------- */

static bool coap_handles(const char *uri) {
    return uri && strncmp(uri, "coap://", 7) == 0;
}

/* coap://host[:port][/...]: the path is ignored, records go to the telemetry topic path */
static bool parse_uri(const char *uri) {
    const char *p = uri + 7;
    size_t n = strcspn(p, ":/");
    if (n == 0 || n >= sizeof(s_host)) return false;
    memcpy(s_host, p, n);
    s_host[n] = '\0';
    s_port = COAP_DEFAULT_PORT_NUM;
    if (p[n] == ':') {
        long port = strtol(p + n + 1, NULL, 10);
        if (port <= 0 || port > 65535) return false;
        s_port = (uint16_t)port;
    }
    return true;
}

/* ---------- libcoap callbacks (run inside coap_io_process, in coap_io_task) ---------- */

static int token_to_id(coap_bin_const_t token) {
    if (token.length != 4) return -1;
    return (int)(((uint32_t)token.s[0] << 24) | ((uint32_t)token.s[1] << 16) |
                 ((uint32_t)token.s[2] << 8) | (uint32_t)token.s[3]);
}

static void mark_unreachable(void) {
    s_retry_at_us = esp_timer_get_time() + (int64_t)RETRY_AFTER_MS * 1000;
    if (s_reachable) {
        s_reachable = false;
        s_cb->on_disconnected();
    }
}

static coap_response_t on_response(coap_session_t *session, const coap_pdu_t *sent,
                                   const coap_pdu_t *received, const coap_mid_t mid) {
    (void)session; (void)sent; (void)mid;
    int id = token_to_id(coap_pdu_get_token(received));
    unsigned code = (unsigned)coap_pdu_get_code(received);
    /* Empty ACK only confirms receipt; keep waiting for the separate response. */
    if (id <= 0 || code == COAP_EMPTY_CODE) return COAP_RESPONSE_OK;

    if (s_waiting > 0) s_waiting--;
    s_last_progress_us = esp_timer_get_time();

    if (COAP_RESPONSE_CLASS(code) == 2) {
        s_cb->on_delivered(id);                        /* ACK of the CON with 2.xx: delivered */
    } else {
        /* the server answered but did not accept the record: keep it pending */
        ESP_LOGW(TAG, "id %d rejected by server: %u.%02u", id, code >> 5, code & 0x1F);
        s_cb->on_lost(id);
        mark_unreachable();                            /* do not resend in a tight loop */
    }
    return COAP_RESPONSE_OK;
}

static void on_nack(coap_session_t *session, const coap_pdu_t *sent,
                    const coap_nack_reason_t reason, const coap_mid_t mid) {
    (void)session; (void)mid;
    if (s_waiting > 0) s_waiting--;
    s_last_progress_us = esp_timer_get_time();
    int id = sent ? token_to_id(coap_pdu_get_token(sent)) : -1;
    s_cb->on_lost(id);                                 /* still pending on the SD */
    if (s_closing) return;                             /* we closed the session: server not at fault */
    ESP_LOGW(TAG, "id %d not confirmed (reason %d)", id, (int)reason);
    mark_unreachable();
}

/* ---------- session (coap_io_task only) ---------- */

static void open_session(void) {
    coap_str_const_t host = { .length = strlen(s_host), .s = (const uint8_t *)s_host };
    coap_addr_info_t *info = coap_resolve_address_info(&host, s_port, s_port, s_port, s_port,
                                                       0, COAP_URI_SCHEME_COAP_BIT,
                                                       COAP_RESOLVE_TYPE_REMOTE);
    if (info == NULL) {
        ESP_LOGW(TAG, "Cannot resolve %s", s_host);
        s_retry_at_us = esp_timer_get_time() + (int64_t)RETRY_AFTER_MS * 1000;
        return;
    }
    s_session = coap_new_client_session(s_ctx, NULL, &info->addr, COAP_PROTO_UDP);
    coap_free_address_info(info);
    if (s_session == NULL) {
        ESP_LOGE(TAG, "Cannot create CoAP session");
        return;
    }
    /* RFC 7252 defaults, set explicitly: ACK_TIMEOUT 2 s, MAX_RETRANSMIT 4 (RF14) */
    coap_session_set_ack_timeout(s_session, (coap_fixed_point_t){ 2, 0 });
    coap_session_set_max_retransmit(s_session, 4);
    s_retry_at_us = 0;                                 /* try at once */
    ESP_LOGI(TAG, "CoAP session to %s:%u", s_host, (unsigned)s_port);
}

static void close_session(void) {
    if (s_session) {
        s_closing = true;
        coap_session_release(s_session);
        s_session = NULL;
        s_closing = false;
    }
    if (s_reachable) {
        s_reachable = false;
        s_cb->on_disconnected();
    }
}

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

/* Builds and sends one CON POST; false if it could not be sent */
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
    return coap_send(s_session, pdu) != COAP_INVALID_MID;   /* coap_send frees the pdu */
}

/* ---------- task ---------- */

static bool lib_start(bool synced) {
    coap_startup();                                    /* fixes libcoap's clock origin: now */
    s_ctx = coap_new_context(NULL);
    if (s_ctx == NULL) {
        ESP_LOGE(TAG, "Cannot create CoAP context");
        coap_cleanup();
        return false;
    }
    coap_register_response_handler(s_ctx, on_response);
    coap_register_nack_handler(s_ctx, on_nack);
    s_lib_synced = synced;
    s_waiting = 0;
    return true;
}

static void lib_stop(void) {
    close_session();
    s_closing = true;                                  /* queued CONs may be NACKed while freed */
    if (s_ctx) {
        coap_free_context(s_ctx);
        s_ctx = NULL;
    }
    coap_cleanup();
    s_closing = false;
    s_waiting = 0;
}

static void coap_io_task(void *arg) {
    (void)arg;
    for (;;) {
        bool synced = (system_status_get() & SYS_STATUS_TIME_SYNCED) != 0;
        int64_t now = esp_timer_get_time();
        bool sync_wait_over = (now - s_wifi_up_since_us) >= (int64_t)SYNC_WAIT_MS * 1000;

        if (s_ctx == NULL) {
            if (s_wifi_up && (synced || sync_wait_over)) {
                lib_start(synced);
            }
        } else if (!s_lib_synced && synced) {
            /* started before the SNTP sync: restart libcoap so no timer predates the jump.
             * Unconfirmed records stay pending and are resent from the cursor. */
            ESP_LOGI(TAG, "Clock synchronised: restarting CoAP");
            lib_stop();
            continue;
        } else if (s_waiting > 0 && now - s_last_progress_us > (int64_t)STALL_MS * 1000) {
            ESP_LOGW(TAG, "No response nor NACK for %d s: restarting CoAP", STALL_MS / 1000);
            lib_stop();
            continue;
        }

        if (s_ctx != NULL) {
            if (s_wifi_up && s_session == NULL && now >= s_retry_at_us) {
                open_session();
            } else if (!s_wifi_up && s_session != NULL) {
                close_session();
            }
        }

        /* UDP has no connection: "connected" = session ready and server not known to be down */
        if (s_session && !s_reachable && esp_timer_get_time() >= s_retry_at_us) {
            s_reachable = true;
            s_cb->on_connected();                      /* telemetry resends from the cursor */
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

        if (s_session) {
            coap_io_process(s_ctx, IO_WAIT_MS);        /* receives, retransmits, runs callbacks */
        } else if (s_wifi_up) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));              /* waiting for SNTP or retry */
        } else {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(RETRY_AFTER_MS));   /* woken by Wi-Fi events */
        }
    }
}

/* ---------- Wi-Fi events (event loop task): only flags + wake the I/O task ---------- */

static void on_got_ip(void *arg, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)arg; (void)base; (void)event_id; (void)event_data;
    s_wifi_up_since_us = esp_timer_get_time();
    s_wifi_up = true;
    if (s_io_task) xTaskNotifyGive(s_io_task);
}

static void on_wifi_lost(void *arg, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)arg; (void)base; (void)event_id; (void)event_data;
    s_wifi_up = false;
    if (s_io_task) xTaskNotifyGive(s_io_task);
}

/* ---------- transport interface ---------- */

static esp_err_t coap_start(const char *uri, const transport_callbacks_t *cb) {
    if (!coap_handles(uri) || cb == NULL || !parse_uri(uri)) return ESP_ERR_INVALID_ARG;
    s_cb = cb;

    s_tx_queue = xQueueCreate(SEND_QUEUE_LEN, sizeof(coap_tx_t));
    if (s_tx_queue == NULL) return ESP_ERR_NO_MEM;

    esp_err_t err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip, NULL);
    if (err != ESP_OK) return err;
    err = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_wifi_lost, NULL);
    if (err != ESP_OK) return err;
    s_wifi_up = (system_status_get() & SYS_STATUS_WIFI_UP) != 0;
    s_wifi_up_since_us = esp_timer_get_time();

    if (xTaskCreate(coap_io_task, "coap_io_task", 6144, NULL, 4, &s_io_task) != pdPASS) return ESP_FAIL;
    ESP_LOGI(TAG, "CoAP transport ready (%s)", uri);
    return ESP_OK;
}

/* Full stop and restart of the CoAP task comes with RF13 (switch at run time) */
static void coap_stop(void) {
    esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip);
    esp_event_handler_unregister(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_wifi_lost);
    s_wifi_up = false;
    if (s_io_task) xTaskNotifyGive(s_io_task);         /* the task closes the session */
}

static int coap_send_record(const char *path, const char *payload, size_t len) {
    if (s_tx_queue == NULL || strlen(path) >= PATH_MAX_LEN) return -1;
    coap_tx_t tx = { .len = len };
    tx.payload = malloc(len);
    if (tx.payload == NULL) return -1;
    memcpy(tx.payload, payload, len);
    snprintf(tx.path, sizeof(tx.path), "%s", path);

    int id = s_next_id++;                               /* only telemetry_task sends */
    if (s_next_id <= 0) s_next_id = 1;
    tx.id = id;
    if (xQueueSend(s_tx_queue, &tx, 0) != pdTRUE) {
        free(tx.payload);
        return -1;
    }
    return id;
}

const transport_t transport_coap = {
    .name = "CoAP",
    .handles = coap_handles,
    .start = coap_start,
    .stop = coap_stop,
    .send = coap_send_record,
};