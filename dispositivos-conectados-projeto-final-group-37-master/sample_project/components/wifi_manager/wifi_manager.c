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

#define WIFI_RECONNECT_INTERVAL_MS 5000

static esp_netif_t *s_sta_netif = NULL;
static TimerHandle_t s_reconnect_timer = NULL;
static bool s_is_connected = false;
static bool s_wifi_started = false;

static void reconnect_timer_cb(TimerHandle_t xTimer) {
    (void)xTimer;
    ESP_LOGI(TAG, "Periodic reconnect attempt to AP...");
    esp_wifi_connect();
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data) {
    (void)arg;
    if (event_base == WIFI_EVENT) {
        switch (event_id) {
            case WIFI_EVENT_STA_START:
                ESP_LOGI(TAG, "Wi-Fi Station started. Connecting...");
                esp_wifi_connect();
                break;

            case WIFI_EVENT_STA_CONNECTED:
                ESP_LOGI(TAG, "Associated with AP. Waiting for IP...");
                break;

            case WIFI_EVENT_STA_DISCONNECTED:
                s_is_connected = false;
                system_status_clear(SYS_STATUS_WIFI_UP | SYS_STATUS_SERVER_UP);
                ESP_LOGW(TAG, "Wi-Fi disconnected/failed. Retrying in %d ms",
                         WIFI_RECONNECT_INTERVAL_MS);

                oplog_log(OPLOG_LEVEL_WARN, OPLOG_WIFI_DISCONNECTED, "Wi-Fi disconnected. Reconnecting...");

                if (s_reconnect_timer) {
                    xTimerStart(s_reconnect_timer, 0);
                }
                break;

            default:
                break;
        }
    } else if (event_base == IP_EVENT) {
        if (event_id == IP_EVENT_STA_GOT_IP) {
            ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
            s_is_connected = true;

            if (s_reconnect_timer) {
                xTimerStop(s_reconnect_timer, 0);
            }

            system_status_set(SYS_STATUS_WIFI_UP);

            ESP_LOGI(TAG, "IPv4 acquired! IP: " IPSTR ", Mask: " IPSTR ", GW: " IPSTR,
                     IP2STR(&event->ip_info.ip),
                     IP2STR(&event->ip_info.netmask),
                     IP2STR(&event->ip_info.gw));

            oplog_log(OPLOG_LEVEL_INFO, OPLOG_WIFI_CONNECTED, "Wi-Fi connected and IPv4 acquired");
        }
    }
}

esp_err_t wifi_manager_init(void) {
    if (s_sta_netif != NULL) {
        return ESP_OK;
    }

    esp_err_t ret = esp_netif_init();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_netif_init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_event_loop_create_default failed: %s", esp_err_to_name(ret));
        return ret;
    }

    s_sta_netif = esp_netif_create_default_wifi_sta();
    if (!s_sta_netif) {
        ESP_LOGE(TAG, "Failed to create default Wi-Fi STA netif");
        return ESP_FAIL;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ret = esp_wifi_init(&cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = esp_event_handler_instance_register(WIFI_EVENT,
                                              ESP_EVENT_ANY_ID,
                                              &wifi_event_handler,
                                              NULL,
                                              NULL);
    if (ret != ESP_OK) return ret;

    ret = esp_event_handler_instance_register(IP_EVENT,
                                              IP_EVENT_STA_GOT_IP,
                                              &wifi_event_handler,
                                              NULL,
                                              NULL);
    if (ret != ESP_OK) return ret;

    s_reconnect_timer = xTimerCreate("wifi_retry_tmr",
                                     pdMS_TO_TICKS(WIFI_RECONNECT_INTERVAL_MS),
                                     pdFALSE,
                                     NULL,
                                     reconnect_timer_cb);
    return ESP_OK;
}

esp_err_t wifi_manager_start(void) {
    if (s_wifi_started) {
        return ESP_OK;
    }

    if (!config_has_valid_wifi()) {
        ESP_LOGW(TAG, "No valid Wi-Fi credentials on SD card.");
        ESP_LOGI(TAG, "Activating Provisioning mode (RF10).");
        system_status_set(SYS_STATUS_PROVISIONING);
        oplog_log(OPLOG_LEVEL_WARN, OPLOG_WIFI_NO_CREDENTIALS, "No Wi-Fi credentials. Provisioning active");
        return ESP_OK;
    }

    system_status_clear(SYS_STATUS_PROVISIONING);

    wifi_config_t wifi_cfg = {0};
    config_get_wifi_ssid((char *)wifi_cfg.sta.ssid, sizeof(wifi_cfg.sta.ssid));
    config_get_wifi_pass((char *)wifi_cfg.sta.password, sizeof(wifi_cfg.sta.password));

    wifi_cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    wifi_cfg.sta.pmf_cfg.capable = true;
    wifi_cfg.sta.pmf_cfg.required = false;

    esp_err_t ret = esp_wifi_set_mode(WIFI_MODE_STA);
    if (ret == ESP_OK) {
        ret = esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg);
    }
    memset(&wifi_cfg, 0, sizeof(wifi_cfg)); 
    if (ret != ESP_OK) {
        return ret;
    }

    ret = esp_wifi_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start Wi-Fi: %s", esp_err_to_name(ret));
        return ret;
    }

    s_wifi_started = true;
    ESP_LOGI(TAG, "Wi-Fi Station started successfully.");
    return ESP_OK;
}

bool wifi_manager_is_connected(void) {
    return s_is_connected;
}