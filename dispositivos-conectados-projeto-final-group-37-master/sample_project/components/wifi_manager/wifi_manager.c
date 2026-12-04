#include "wifi_manager.h"
#include "config.h"
#include "system_status.h"
#include "oplog.h"

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include <string.h>

static const char *TAG = "WIFI_MGR";

#define WIFI_RECONNECT_INTERVAL_MS  5000
#define PROVISIONING_RETRY_MS       30000  /* RF10: password recusada -> tenta de vez em quando */
#define WIFI_AUTH_FAIL_LIMIT        3      /* consecutive rejections before provisioning (RF10) */
#define WIFI_LISTEN_INTERVAL        20      /* RF11: o rádio acorda 1 em cada 10 beacons */

static esp_netif_t *s_sta_netif = NULL;
static TimerHandle_t s_reconnect_timer = NULL;
static bool s_is_connected = false;
static bool s_wifi_started = false;
static bool s_associated = false;          /* associated with an AP (may still lack an IP) */
static bool s_retry_enabled = false;       /* false while waiting for config in provisioning */
static bool s_reconfigure_pending = false; /* new credentials: apply after the disconnect event */
static bool s_slow_retry = false;          /* provisioning by rejected password: keep trying slowly */
static bool s_wifi_was_up = true;          /* audit.log: regista só a 1.ª desconexão */
static uint32_t s_auth_failures = 0;

/* Reasons that mean "wrong credentials", not "AP temporarily absent" */
static bool is_auth_failure(uint8_t reason) {
    return reason == WIFI_REASON_AUTH_FAIL ||
           reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
           reason == WIFI_REASON_HANDSHAKE_TIMEOUT ||
           reason == WIFI_REASON_MIC_FAILURE;
}

static void enter_provisioning(const char *why) {
    s_retry_enabled = false;
    if (s_reconnect_timer) xTimerStop(s_reconnect_timer, 0);
    system_status_clear(SYS_STATUS_WIFI_CONNECTING);
    system_status_set(SYS_STATUS_PROVISIONING);
    ESP_LOGW(TAG, "Provisioning mode: %s", why);
    char msg[80];
    snprintf(msg, sizeof(msg), "Provisioning mode: %s", why);
    oplog_log(OPLOG_LEVEL_WARN, OPLOG_WIFI_PROVISIONING, msg);
}

static void start_slow_retry(void) {
    s_slow_retry = true;
    if (s_reconnect_timer) {
        xTimerChangePeriod(s_reconnect_timer, pdMS_TO_TICKS(PROVISIONING_RETRY_MS), 0);
        xTimerStart(s_reconnect_timer, 0);
    }
    ESP_LOGW(TAG, "Retrying the stored credentials every %d s", PROVISIONING_RETRY_MS / 1000);
}

static void stop_slow_retry(void) {
    s_slow_retry = false;
    if (s_reconnect_timer) {
        xTimerChangePeriod(s_reconnect_timer, pdMS_TO_TICKS(WIFI_RECONNECT_INTERVAL_MS), 0);
        xTimerStop(s_reconnect_timer, 0);
    }
}

/* Fills the station config from the config module; the caller wipes it after use */
static void load_sta_config(wifi_config_t *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    config_get_wifi_ssid((char *)cfg->sta.ssid, sizeof(cfg->sta.ssid));
    config_get_wifi_pass((char *)cfg->sta.password, sizeof(cfg->sta.password));
    cfg->sta.threshold.authmode = (cfg->sta.password[0] == '\0') ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    cfg->sta.pmf_cfg.capable = true;
    cfg->sta.pmf_cfg.required = false;
    cfg->sta.listen_interval = WIFI_LISTEN_INTERVAL;
}

static esp_err_t set_sta_config_from_config(void) {
    wifi_config_t cfg;
    load_sta_config(&cfg);
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    memset(&cfg, 0, sizeof(cfg));                    /* do not leave the password on the stack */
    return err;
}

/* True if the driver already uses the SSID/password stored in config */
static bool driver_matches_config(void) {
    wifi_config_t current, wanted;
    if (esp_wifi_get_config(WIFI_IF_STA, &current) != ESP_OK) return false;
    load_sta_config(&wanted);
    bool same = strncmp((char *)current.sta.ssid, (char *)wanted.sta.ssid, sizeof(wanted.sta.ssid)) == 0 &&
                strncmp((char *)current.sta.password, (char *)wanted.sta.password, sizeof(wanted.sta.password)) == 0;
    memset(&current, 0, sizeof(current));
    memset(&wanted, 0, sizeof(wanted));
    return same;
}

/* Connects with the credentials in config, at boot or after provisioning (lab: Wi-Fi, 2.4) */
static void apply_network_config(void) {
    stop_slow_retry();
    if (!config_has_valid_wifi()) {
        enter_provisioning("No valid Wi-Fi credentials");
        return;
    }
    s_auth_failures = 0;
    s_retry_enabled = true;
    system_status_clear(SYS_STATUS_WIFI_AUTH_FAIL);
    system_status_set(SYS_STATUS_WIFI_CONNECTING);
    if (s_reconnect_timer) xTimerStop(s_reconnect_timer, 0);

    if (!s_wifi_started) {
        esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
        if (err == ESP_OK) err = set_sta_config_from_config();
        if (err == ESP_OK) err = esp_wifi_start();     /* WIFI_EVENT_STA_START -> esp_wifi_connect() */
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Wi-Fi start failed: %s", esp_err_to_name(err));
            return;
        }
        s_wifi_started = true;
        esp_wifi_set_ps(WIFI_PS_MAX_MODEM);            /* RF11: o rádio dorme entre beacons */
        esp_wifi_set_max_tx_power(52);                 /* RF11 + menos picos de corrente: 13 dBm */
    } else if (s_associated) {
        s_reconfigure_pending = true;                  /* finish in the STA_DISCONNECTED handler */
        esp_wifi_disconnect();
    } else {
        esp_wifi_disconnect();                         /* stop a pending attempt, if any */
        set_sta_config_from_config();
        esp_wifi_connect();
    }
    ESP_LOGI(TAG, "Connecting with the configured network");
}

static void reconnect_timer_cb(TimerHandle_t timer) {
    (void)timer;
    if (s_retry_enabled || s_slow_retry) esp_wifi_connect();
}

/* CONFIG_CHANGED (ADR 0011): react only if the network part of the config changed,
 * or if the node is waiting for configuration (provisioning) */
static void on_config_changed(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg; (void)base; (void)id; (void)data;
    if (!config_has_valid_wifi()) return;              /* still nothing to connect to */
    bool provisioning = (system_status_get() & SYS_STATUS_PROVISIONING) != 0;
    if (provisioning || !s_wifi_started || !driver_matches_config()) {
        apply_network_config();
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
    (void)arg;
    if (event_base == WIFI_EVENT) {
        switch (event_id) {
            case WIFI_EVENT_STA_START:
                if (s_retry_enabled) esp_wifi_connect();
                break;

            case WIFI_EVENT_STA_CONNECTED:
                s_associated = true;
                ESP_LOGI(TAG, "Associated with AP. Waiting for IP...");
                break;

            case WIFI_EVENT_STA_DISCONNECTED: {
                wifi_event_sta_disconnected_t *info = (wifi_event_sta_disconnected_t *)event_data;
                s_associated = false;
                s_is_connected = false;
                system_status_clear(SYS_STATUS_WIFI_UP | SYS_STATUS_SERVER_UP);

                if (s_reconfigure_pending) {           /* old link closed: use the new credentials */
                    s_reconfigure_pending = false;
                    set_sta_config_from_config();
                    esp_wifi_connect();
                    break;
                }
                if (!s_retry_enabled) {                /* provisioning */
                    if (s_slow_retry && s_reconnect_timer) xTimerStart(s_reconnect_timer, 0);
                    break;
                }          /* provisioning: wait for new config */

                if (is_auth_failure(info->reason)) {
                    s_auth_failures++;
                    ESP_LOGW(TAG, "Credentials rejected (reason %d), %lu/%d", info->reason,
                             (unsigned long)s_auth_failures, WIFI_AUTH_FAIL_LIMIT);
                    if (s_auth_failures >= WIFI_AUTH_FAIL_LIMIT) {
                        system_status_set(SYS_STATUS_WIFI_AUTH_FAIL);
                        oplog_log(OPLOG_LEVEL_ERROR, OPLOG_WIFI_AUTH_FAILED, "Wi-Fi credentials rejected");
                        enter_provisioning("Wi-Fi credentials rejected by the AP");
                        start_slow_retry();
                        break;
                    }
                } else {
                    /* AP absent or out of range: keep retrying, not a config problem (RNF2) */
                    ESP_LOGW(TAG, "Disconnected (reason %d): retrying in %d ms", info->reason,
                             WIFI_RECONNECT_INTERVAL_MS);
                }
                if (s_wifi_was_up) {                   /* só a primeira, não cada tentativa */
                    oplog_log(OPLOG_LEVEL_WARN, OPLOG_WIFI_DISCONNECTED, "Wi-Fi disconnected. Reconnecting...");
                    s_wifi_was_up = false;
                }
                if (s_reconnect_timer) xTimerStart(s_reconnect_timer, 0);
                break;
            }
            default:
                break;
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        bool was_provisioning = (system_status_get() & SYS_STATUS_PROVISIONING) != 0;
        s_is_connected = true;
        s_auth_failures = 0;
        stop_slow_retry();
        system_status_clear(SYS_STATUS_WIFI_CONNECTING | SYS_STATUS_WIFI_AUTH_FAIL);
        system_status_set(SYS_STATUS_WIFI_UP);
        ESP_LOGI(TAG, "IPv4 acquired: " IPSTR, IP2STR(&event->ip_info.ip));
        oplog_log(OPLOG_LEVEL_INFO, OPLOG_WIFI_CONNECTED, "Wi-Fi connected and IPv4 acquired");
        s_wifi_was_up = true;

        /* Provisioning ends only when the whole network config is valid (Wi-Fi + server URI) */
        if (was_provisioning && config_has_valid_network()) {
            system_status_clear(SYS_STATUS_PROVISIONING);
            oplog_log(OPLOG_LEVEL_INFO, OPLOG_WIFI_PROVISIONED, "Provisioning completed");
        }
    }
}

esp_err_t wifi_manager_init(void) {
    if (s_sta_netif != NULL) return ESP_OK;

    esp_err_t ret = esp_netif_init();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) return ret;
    ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) return ret;

    s_sta_netif = esp_netif_create_default_wifi_sta();
    if (!s_sta_netif) return ESP_FAIL;

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ret = esp_wifi_init(&cfg);
    if (ret != ESP_OK) return ret;

    ret = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL);
    if (ret == ESP_OK) ret = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL);
    if (ret == ESP_OK) ret = esp_event_handler_register(CONFIG_EVENT, CONFIG_EVENT_CHANGED, &on_config_changed, NULL);
    if (ret != ESP_OK) return ret;

    s_reconnect_timer = xTimerCreate("wifi_retry_tmr", pdMS_TO_TICKS(WIFI_RECONNECT_INTERVAL_MS),
                                     pdFALSE, NULL, reconnect_timer_cb);
    return s_reconnect_timer ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t wifi_manager_start(void) {
    if (!config_has_valid_network()) {
        /* RF10: no valid network config -> provisioning. With an SSID we still try to connect */
        enter_provisioning("No valid network configuration");
        if (!config_has_valid_wifi()) return ESP_OK;
    }
    apply_network_config();
    return ESP_OK;
}

bool wifi_manager_is_connected(void) {
    return s_is_connected;
}