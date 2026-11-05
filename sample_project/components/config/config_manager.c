#include "config_manager.h"
#include "cJSON.h"
#include "esp_log.h"
#include "stdio.h"
#include "string.h"
#include "stdlib.h"

static const char *TAG = "CONFIG";
#define CONFIG_PATH "/sdcard/econode.json"

void config_manager_defaults(econode_config_t *c)
{
    memset(c, 0, sizeof(*c));
    c->config_version = ECONODE_CONFIG_VERSION;
    c->node_id = ECONODE_NODE_ID;
    c->sampling_period_s = 2;
    c->telemetry_period_s = 30;
    c->display_enabled = 1;
    strlcpy(c->mqtt_uri, "mqtts://broker.hivemq.com:8883", sizeof(c->mqtt_uri));
    strlcpy(c->mqtt_topic, "econode/1036/telemetry", sizeof(c->mqtt_topic));
}

static void copy_string(char *dst, size_t n, const cJSON *item)
{
    if (cJSON_IsString(item) && item->valuestring != NULL) strlcpy(dst, item->valuestring, n);
}

esp_err_t config_manager_load(econode_config_t *c)
{
    if (c == NULL) return ESP_ERR_INVALID_ARG;
    config_manager_defaults(c);
    FILE *f = fopen(CONFIG_PATH, "rb");
    if (f == NULL) {
        ESP_LOGW(TAG, "Configuration not found; using safe defaults");
        return ESP_ERR_NOT_FOUND;
    }
    char buffer[1024] = {0};
    size_t n = fread(buffer, 1, sizeof(buffer) - 1, f);
    fclose(f);
    cJSON *root = cJSON_ParseWithLength(buffer, n);
    if (root == NULL) return ESP_ERR_INVALID_ARG;
    cJSON *v;
    v = cJSON_GetObjectItem(root, "config_version");
    if (!cJSON_IsNumber(v) || v->valueint != ECONODE_CONFIG_VERSION) {
        cJSON_Delete(root);
        ESP_LOGW(TAG, "Unsupported or missing config_version; using defaults");
        return ESP_ERR_INVALID_VERSION;
    }
    c->config_version = (uint32_t)v->valueint;
    v = cJSON_GetObjectItem(root, "node_id");
    if (cJSON_IsNumber(v) && v->valueint >= 1000 && v->valueint <= 9999) c->node_id = (uint16_t)v->valueint;
    v = cJSON_GetObjectItem(root, "sampling_period_s"); if (cJSON_IsNumber(v) && v->valueint >= 1 && v->valueint <= 3600) c->sampling_period_s = (uint32_t)v->valueint;
    v = cJSON_GetObjectItem(root, "telemetry_period_s"); if (cJSON_IsNumber(v) && v->valueint >= 1 && v->valueint <= 3600) c->telemetry_period_s = (uint32_t)v->valueint;
    v = cJSON_GetObjectItem(root, "display_enabled"); if (cJSON_IsBool(v)) c->display_enabled = (uint8_t)cJSON_IsTrue(v);
    copy_string(c->mqtt_uri, sizeof(c->mqtt_uri), cJSON_GetObjectItem(root, "mqtt_uri"));
    copy_string(c->mqtt_topic, sizeof(c->mqtt_topic), cJSON_GetObjectItem(root, "mqtt_topic"));
    copy_string(c->wifi_ssid, sizeof(c->wifi_ssid), cJSON_GetObjectItem(root, "wifi_ssid"));
    copy_string(c->wifi_password, sizeof(c->wifi_password), cJSON_GetObjectItem(root, "wifi_password"));
    cJSON_Delete(root);
    return ESP_OK;
}

esp_err_t config_manager_save(const econode_config_t *c)
{
    if (c == NULL) return ESP_ERR_INVALID_ARG;
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) return ESP_ERR_NO_MEM;
    cJSON_AddNumberToObject(root, "config_version", ECONODE_CONFIG_VERSION);
    cJSON_AddNumberToObject(root, "node_id", c->node_id);
    cJSON_AddNumberToObject(root, "sampling_period_s", c->sampling_period_s);
    cJSON_AddNumberToObject(root, "telemetry_period_s", c->telemetry_period_s);
    cJSON_AddBoolToObject(root, "display_enabled", c->display_enabled != 0);
    cJSON_AddStringToObject(root, "mqtt_uri", c->mqtt_uri);
    cJSON_AddStringToObject(root, "mqtt_topic", c->mqtt_topic);
    cJSON_AddStringToObject(root, "wifi_ssid", c->wifi_ssid);
    /* Password is deliberately not persisted in logs or source; the JSON file is device-local. */
    cJSON_AddStringToObject(root, "wifi_password", c->wifi_password);
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (text == NULL) return ESP_ERR_NO_MEM;
    FILE *f = fopen(CONFIG_PATH, "wb");
    if (f == NULL) { free(text); return ESP_FAIL; }
    size_t written = fwrite(text, 1, strlen(text), f);
    fclose(f);
    free(text);
    return written > 0 ? ESP_OK : ESP_FAIL;
}
