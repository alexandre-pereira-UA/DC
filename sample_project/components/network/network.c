#include "network.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "mqtt_client.h"
#include "string.h"
#include "stdio.h"
#include "nvs_flash.h"
static const char *TAG = "NETWORK";
static esp_mqtt_client_handle_t s_mqtt;
static volatile bool s_connected;
static char s_topic[96];
static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) esp_wifi_connect();
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) { s_connected = false; esp_wifi_connect(); }
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) s_connected = true;
}
static void mqtt_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == MQTT_EVENT_CONNECTED) s_connected = true;
    if (id == MQTT_EVENT_DISCONNECTED) s_connected = false;
}
esp_err_t network_start(const econode_config_t *c)
{
    if (!c) return ESP_ERR_INVALID_ARG;
    strlcpy(s_topic, c->mqtt_topic, sizeof(s_topic));
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    esp_netif_create_default_wifi_sta();
    err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) return err;
    wifi_init_config_t wi = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&wi);
    if (err != ESP_OK) return err;
    err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
    if (err != ESP_OK) return err;
    err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL);
    if (err != ESP_OK) return err;
    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, c->wifi_ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, c->wifi_password, sizeof(wc.sta.password));
    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) return err;
    err = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (err != ESP_OK) return err;
    err = esp_wifi_start();
    if (err != ESP_OK) return err;
    esp_mqtt_client_config_t mc = { .broker.address.uri = c->mqtt_uri };
    s_mqtt = esp_mqtt_client_init(&mc);
    if (s_mqtt) { esp_mqtt_client_register_event(s_mqtt, ESP_EVENT_ANY_ID, mqtt_event, NULL); esp_mqtt_client_start(s_mqtt); }
    ESP_LOGI(TAG, "Network services started (credentials are never logged)");
    return ESP_OK;
}
bool network_is_connected(void) { return s_connected; }
esp_err_t network_publish_sample(const sensor_sample_t *s)
{
    if (!s || !s_mqtt || !s_connected) return ESP_ERR_INVALID_STATE;
    if (s->format_version != SENSOR_DATA_FORMAT_VERSION) return ESP_ERR_INVALID_VERSION;
    char payload[160];
    int n = snprintf(payload, sizeof(payload), "{\"format_version\":%u,\"t\":%.3f,\"h\":%.3f,\"ts\":%lld,\"n\":%lu}",
                     s->format_version, s->temperature, s->humidity,
                     (long long)s->timestamp_ms, (unsigned long)s->counter);
    if (n <= 0) return ESP_FAIL;
    return esp_mqtt_client_publish(s_mqtt, s_topic, payload, n, 1, 0) >= 0 ? ESP_OK : ESP_FAIL;
}
