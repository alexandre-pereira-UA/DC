#include "config.h"
#include "cJSON.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static const char *TAG = "CONFIG";

#define DEFAULT_CONFIG_VERSION     1
#define DEFAULT_NODE_ID            1036
#define DEFAULT_SAMPLING_PERIOD    2
#define DEFAULT_TELEMETRY_URI      ""
#define DEFAULT_TELEMETRY_TOPIC    "econode/1036/"
#define DEFAULT_BLE_UUID_BASE      "E0C0DE00-0000-4000-8000-00000000040C"
#define DEFAULT_BL_MIN_PCT         6
#define DEFAULT_BL_HYST_MV         80
#define DEFAULT_BL_POLL_MS         200
#define DEFAULT_BACKLIGHT_PERIOD_MS      200
#define DEFAULT_BACKLIGHT_MIN_DUTY_PCT   5
#define DEFAULT_BACKLIGHT_HYSTERESIS_MV  30
#define DEFAULT_POT_FULL_SCALE_MV        3300
#define DEFAULT_NTP_SERVER         "pool.ntp.org"

typedef struct {
    uint8_t  config_version;
    uint8_t  bl_min_pct;
    uint16_t bl_hyst_mv;
    uint16_t bl_poll_ms;
    backlight_config_t backlight;
    uint16_t node_id;
    uint32_t sampling_period_sec;
    char     telemetry_uri[128];
    char     telemetry_topic[64];
    char     ble_uuid_base[40];
    char     wifi_ssid[33];
    char     wifi_pass[65];
    char     ntp_server[64];
} app_config_t;



static app_config_t s_cfg;
static SemaphoreHandle_t s_cfg_mutex = NULL;
static SemaphoreHandle_t s_spi_mutex = NULL;
static void load_defaults(void) {
    s_cfg.bl_min_pct = DEFAULT_BL_MIN_PCT;
    s_cfg.bl_hyst_mv = DEFAULT_BL_HYST_MV;
    s_cfg.bl_poll_ms = DEFAULT_BL_POLL_MS;
    s_cfg.config_version = DEFAULT_CONFIG_VERSION;
    s_cfg.backlight.period_ms         = DEFAULT_BACKLIGHT_PERIOD_MS;
    s_cfg.backlight.min_duty_pct      = DEFAULT_BACKLIGHT_MIN_DUTY_PCT;
    s_cfg.backlight.hysteresis_mv     = DEFAULT_BACKLIGHT_HYSTERESIS_MV;
    s_cfg.backlight.pot_full_scale_mv = DEFAULT_POT_FULL_SCALE_MV;
    s_cfg.node_id = DEFAULT_NODE_ID;
    s_cfg.sampling_period_sec = DEFAULT_SAMPLING_PERIOD;
    strncpy(s_cfg.telemetry_uri, DEFAULT_TELEMETRY_URI, sizeof(s_cfg.telemetry_uri) - 1);
    strncpy(s_cfg.telemetry_topic, DEFAULT_TELEMETRY_TOPIC, sizeof(s_cfg.telemetry_topic) - 1);
    strncpy(s_cfg.ble_uuid_base, DEFAULT_BLE_UUID_BASE, sizeof(s_cfg.ble_uuid_base) - 1);
    s_cfg.telemetry_uri[sizeof(s_cfg.telemetry_uri) - 1] = '\0';
    s_cfg.telemetry_topic[sizeof(s_cfg.telemetry_topic) - 1] = '\0';
    s_cfg.ble_uuid_base[sizeof(s_cfg.ble_uuid_base) - 1] = '\0';
    strncpy(s_cfg.ntp_server, DEFAULT_NTP_SERVER, sizeof(s_cfg.ntp_server) - 1);
    s_cfg.ntp_server[sizeof(s_cfg.ntp_server) - 1] = '\0';
    s_cfg.wifi_ssid[0] = '\0'; 
    s_cfg.wifi_pass[0] = '\0'; 
}

ESP_EVENT_DEFINE_BASE(CONFIG_EVENT);

static void notify_config_changed(void) {
    /* Fails harmlessly if the default event loop does not exist yet */
    esp_event_post(CONFIG_EVENT, CONFIG_EVENT_CHANGED, NULL, 0, 0);
}

static cJSON* config_to_json(void) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;

    cJSON *bl = cJSON_AddObjectToObject(root, "backlight");
    if (bl) {
        cJSON_AddNumberToObject(bl, "period_ms", s_cfg.backlight.period_ms);
        cJSON_AddNumberToObject(bl, "min_duty_pct", s_cfg.backlight.min_duty_pct);
        cJSON_AddNumberToObject(bl, "hysteresis_mv", s_cfg.backlight.hysteresis_mv);
        cJSON_AddNumberToObject(bl, "pot_full_scale_mv", s_cfg.backlight.pot_full_scale_mv);
    };
    cJSON_AddNumberToObject(root, "config_version", s_cfg.config_version);
    cJSON_AddNumberToObject(root, "node_id", s_cfg.node_id);
    cJSON_AddNumberToObject(root, "sampling_period", s_cfg.sampling_period_sec);
    cJSON_AddStringToObject(root, "telemetry_uri", s_cfg.telemetry_uri);
    cJSON_AddStringToObject(root, "telemetry_topic", s_cfg.telemetry_topic);
    cJSON_AddStringToObject(root, "ble_uuid_base", s_cfg.ble_uuid_base);
    cJSON_AddStringToObject(root, "wifi_ssid", s_cfg.wifi_ssid);
    cJSON_AddStringToObject(root, "wifi_pass", s_cfg.wifi_pass);
    cJSON_AddStringToObject(root, "ntp_server", s_cfg.ntp_server);

    return root;
}

esp_err_t config_save_to_sd(void) {
    if (s_spi_mutex && xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    cJSON *root = config_to_json();
    if (!root) {
        if (s_spi_mutex) xSemaphoreGive(s_spi_mutex);
        return ESP_ERR_NO_MEM;
    }

    char *json_str = cJSON_Print(root);
    cJSON_Delete(root);
    if (!json_str) {
        if (s_spi_mutex) xSemaphoreGive(s_spi_mutex);
        return ESP_ERR_NO_MEM;
    }

    const char *tmp_path = "/sdcard/config.tmp";
    FILE *f = fopen(tmp_path, "w");
    if (!f) {
        ESP_LOGE(TAG, "Failed to open %s", tmp_path);
        free(json_str);
        if (s_spi_mutex) xSemaphoreGive(s_spi_mutex);
        return ESP_FAIL;
    }

    bool write_ok = (fputs(json_str, f) >= 0);
    bool close_ok = (fclose(f) == 0);
    free(json_str);

    if (!write_ok || !close_ok) {
        ESP_LOGE(TAG, "Write/Close failed for %s", tmp_path);
        unlink(tmp_path);
        if (s_spi_mutex) xSemaphoreGive(s_spi_mutex);
        return ESP_FAIL;
    }

    unlink(ECONODE_CONFIG_FILE_PATH);
    rename(tmp_path, ECONODE_CONFIG_FILE_PATH);

    if (s_spi_mutex) xSemaphoreGive(s_spi_mutex);
    ESP_LOGI(TAG, "Config securely persisted to %s", ECONODE_CONFIG_FILE_PATH);
    return ESP_OK;
}

esp_err_t config_init(SemaphoreHandle_t spi_mutex) {
    s_spi_mutex = spi_mutex;
    if (!s_cfg_mutex) {
        s_cfg_mutex = xSemaphoreCreateMutex();
    }

    load_defaults();

    if (!s_spi_mutex || xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        ESP_LOGW(TAG, "SPI unavailable, using default configuration.");
        return ESP_OK;
    }

    struct stat st;
    if (stat(ECONODE_CONFIG_FILE_PATH, &st) != 0 && stat("/sdcard/config.tmp", &st) == 0) {
        rename("/sdcard/config.tmp", ECONODE_CONFIG_FILE_PATH);
    }

    if (stat(ECONODE_CONFIG_FILE_PATH, &st) != 0) {
        if (s_spi_mutex) xSemaphoreGive(s_spi_mutex);
        ESP_LOGI(TAG, "Config file missing. Generating initial %s...", ECONODE_CONFIG_FILE_PATH);
        return config_save_to_sd();
    }

    FILE *f = fopen(ECONODE_CONFIG_FILE_PATH, "r");
    if (!f) {
        if (s_spi_mutex) xSemaphoreGive(s_spi_mutex);
        return ESP_FAIL;
    }

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    char *buf = malloc(size + 1);
    if (!buf) {
        fclose(f);
        if (s_spi_mutex) xSemaphoreGive(s_spi_mutex);
        return ESP_ERR_NO_MEM;
    }

    fread(buf, 1, size, f);
    buf[size] = '\0';
    fclose(f);
    if (s_spi_mutex) xSemaphoreGive(s_spi_mutex);

    cJSON *root = cJSON_Parse(buf);
    free(buf);

    if (!root) {
        ESP_LOGE(TAG, "Invalid JSON formatting in config file!");
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);

    cJSON *bl = cJSON_GetObjectItem(root, "backlight");
    if (bl && cJSON_IsObject(bl)) {
        cJSON *v = cJSON_GetObjectItem(bl, "period_ms");
        if (v && cJSON_IsNumber(v) && v->valueint >= 50 && v->valueint <= 2000)
            s_cfg.backlight.period_ms = (uint16_t)v->valueint;
        v = cJSON_GetObjectItem(bl, "min_duty_pct");
        if (v && cJSON_IsNumber(v) && v->valueint >= 0 && v->valueint <= 50)
            s_cfg.backlight.min_duty_pct = (uint8_t)v->valueint;
        v = cJSON_GetObjectItem(bl, "hysteresis_mv");
        if (v && cJSON_IsNumber(v) && v->valueint >= 0 && v->valueint <= 500)
            s_cfg.backlight.hysteresis_mv = (uint16_t)v->valueint;
        v = cJSON_GetObjectItem(bl, "pot_full_scale_mv");
        if (v && cJSON_IsNumber(v) && v->valueint >= 500 && v->valueint <= 3300)
            s_cfg.backlight.pot_full_scale_mv = (uint16_t)v->valueint;
    }

    cJSON *ver = cJSON_GetObjectItem(root, "config_version");
    if (!ver || !cJSON_IsNumber(ver) || ver->valueint != DEFAULT_CONFIG_VERSION) {
        ESP_LOGE(TAG, "Unsupported or missing config_version!");
        xSemaphoreGive(s_cfg_mutex);
        cJSON_Delete(root);
        return ESP_ERR_INVALID_VERSION;
    }
    s_cfg.config_version = (uint8_t)ver->valueint;

    cJSON *item = cJSON_GetObjectItem(root, "backlight_min_pct");
    if (item && cJSON_IsNumber(item) && item->valueint >= 1 && item->valueint <= 50) {
        s_cfg.bl_min_pct = (uint8_t)item->valueint;
    }

    item = cJSON_GetObjectItem(root, "backlight_hyst_mv");
    if (item && cJSON_IsNumber(item) && item->valueint >= 10 && item->valueint <= 500) {
        s_cfg.bl_hyst_mv = (uint16_t)item->valueint;
    }

    item = cJSON_GetObjectItem(root, "backlight_poll_ms");
    if (item && cJSON_IsNumber(item) && item->valueint >= 50 && item->valueint <= 2000) {
        s_cfg.bl_poll_ms = (uint16_t)item->valueint;
    }

    item = cJSON_GetObjectItem(root, "node_id");
    if (item && cJSON_IsNumber(item)) s_cfg.node_id = (uint16_t)item->valueint;

    item = cJSON_GetObjectItem(root, "sampling_period");
    if (item && cJSON_IsNumber(item)) {
        if (item->valueint >= 1 && item->valueint <= 3600) {
            s_cfg.sampling_period_sec = (uint32_t)item->valueint;
        } else {
            ESP_LOGW(TAG, "Sampling period %d out of range [1, 3600]. Kept default %lu s.",
                     item->valueint, (unsigned long)s_cfg.sampling_period_sec);
        }
    }

    item = cJSON_GetObjectItem(root, "telemetry_uri");
    if (item && cJSON_IsString(item)) strncpy(s_cfg.telemetry_uri, item->valuestring, sizeof(s_cfg.telemetry_uri) - 1);

    item = cJSON_GetObjectItem(root, "telemetry_topic");
    if (item && cJSON_IsString(item)) strncpy(s_cfg.telemetry_topic, item->valuestring, sizeof(s_cfg.telemetry_topic) - 1);

    item = cJSON_GetObjectItem(root, "ble_uuid_base");
    if (item && cJSON_IsString(item)) strncpy(s_cfg.ble_uuid_base, item->valuestring, sizeof(s_cfg.ble_uuid_base) - 1);

    item = cJSON_GetObjectItem(root, "wifi_ssid");
    if (item && cJSON_IsString(item)) strncpy(s_cfg.wifi_ssid, item->valuestring, sizeof(s_cfg.wifi_ssid) - 1);

    item = cJSON_GetObjectItem(root, "wifi_pass");
    if (item && cJSON_IsString(item)) strncpy(s_cfg.wifi_pass, item->valuestring, sizeof(s_cfg.wifi_pass) - 1);

    item = cJSON_GetObjectItem(root, "ntp_server");
    if (item && cJSON_IsString(item) && strlen(item->valuestring) > 0) {
        strncpy(s_cfg.ntp_server, item->valuestring, sizeof(s_cfg.ntp_server) - 1);
        s_cfg.ntp_server[sizeof(s_cfg.ntp_server) - 1] = '\0';
    }

    xSemaphoreGive(s_cfg_mutex);
    cJSON_Delete(root);

    ESP_LOGI(TAG, "Configuration successfully enforced: Node=%u, Period=%lu s",
             s_cfg.node_id, (unsigned long)s_cfg.sampling_period_sec);
    return ESP_OK;
}

uint8_t config_get_version(void) {
    return s_cfg.config_version;
}

uint8_t config_get_backlight_min_pct(void) {
    uint8_t v = DEFAULT_BL_MIN_PCT;
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        v = s_cfg.bl_min_pct;
        xSemaphoreGive(s_cfg_mutex);
    }
    return v;
}

uint16_t config_get_backlight_hyst_mv(void) {
    uint16_t v = DEFAULT_BL_HYST_MV;
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        v = s_cfg.bl_hyst_mv;
        xSemaphoreGive(s_cfg_mutex);
    }
    return v;
}

uint16_t config_get_backlight_poll_ms(void) {
    uint16_t v = DEFAULT_BL_POLL_MS;
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        v = s_cfg.bl_poll_ms;
        xSemaphoreGive(s_cfg_mutex);
    }
    return v;
}

uint16_t config_get_node_id(void) {
    uint16_t id = DEFAULT_NODE_ID;
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        id = s_cfg.node_id;
        xSemaphoreGive(s_cfg_mutex);
    }
    return id;
}

uint32_t config_get_sampling_period(void) {
    uint32_t period = DEFAULT_SAMPLING_PERIOD;
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        period = s_cfg.sampling_period_sec;
        xSemaphoreGive(s_cfg_mutex);
    }
    return period;
}

esp_err_t config_get_telemetry_uri(char *dest, size_t max_len) {
    if (!dest || max_len == 0) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        strncpy(dest, s_cfg.telemetry_uri, max_len - 1);
        dest[max_len - 1] = '\0';
        xSemaphoreGive(s_cfg_mutex);
        return ESP_OK;
    }
    return ESP_ERR_TIMEOUT;
}

esp_err_t config_get_telemetry_topic(char *dest, size_t max_len) {
    if (!dest || max_len == 0) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        strncpy(dest, s_cfg.telemetry_topic, max_len - 1);
        dest[max_len - 1] = '\0';
        xSemaphoreGive(s_cfg_mutex);
        return ESP_OK;
    }
    return ESP_ERR_TIMEOUT;
}

esp_err_t config_get_ble_uuid_base(char *dest, size_t max_len) {
    if (!dest || max_len == 0) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        strncpy(dest, s_cfg.ble_uuid_base, max_len - 1);
        dest[max_len - 1] = '\0';
        xSemaphoreGive(s_cfg_mutex);
        return ESP_OK;
    }
    return ESP_ERR_TIMEOUT;
}

esp_err_t config_get_wifi_ssid(char *dest, size_t max_len) {
    if (!dest || max_len == 0) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        strncpy(dest, s_cfg.wifi_ssid, max_len - 1);
        dest[max_len - 1] = '\0';
        xSemaphoreGive(s_cfg_mutex);
        return ESP_OK;
    }
    return ESP_ERR_TIMEOUT;
}

esp_err_t config_get_wifi_pass(char *dest, size_t max_len) {
    if (!dest || max_len == 0) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        strncpy(dest, s_cfg.wifi_pass, max_len - 1);
        dest[max_len - 1] = '\0';
        xSemaphoreGive(s_cfg_mutex);
        return ESP_OK;
    }
    return ESP_ERR_TIMEOUT;
}

esp_err_t config_get_ntp_server(char *dest, size_t max_len) {
    if (!dest || max_len == 0) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        strncpy(dest, s_cfg.ntp_server, max_len - 1);
        dest[max_len - 1] = '\0';
        xSemaphoreGive(s_cfg_mutex);
        return ESP_OK;
    }
    return ESP_ERR_TIMEOUT;
}

bool config_has_valid_wifi(void) {
    bool valid = false;
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        valid = (strlen(s_cfg.wifi_ssid) > 0);
        xSemaphoreGive(s_cfg_mutex);
    }
    return valid;
}

esp_err_t config_set_sampling_period(uint32_t period_sec) {
    if (period_sec < 1 || period_sec > 3600) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        s_cfg.sampling_period_sec = period_sec;
        xSemaphoreGive(s_cfg_mutex);
        esp_err_t err = config_save_to_sd();
        notify_config_changed();
        return err;
    }
    return ESP_ERR_TIMEOUT;
}

esp_err_t config_set_wifi(const char *ssid, const char *pass) {
    if (!ssid || !pass) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        strncpy(s_cfg.wifi_ssid, ssid, sizeof(s_cfg.wifi_ssid) - 1);
        strncpy(s_cfg.wifi_pass, pass, sizeof(s_cfg.wifi_pass) - 1);
        xSemaphoreGive(s_cfg_mutex);
        esp_err_t err = config_save_to_sd();
        notify_config_changed();
        return err;
    }
    return ESP_ERR_TIMEOUT;
}

void config_get_backlight(backlight_config_t *out) {
    if (!out) return;
    *out = (backlight_config_t){ DEFAULT_BACKLIGHT_PERIOD_MS, DEFAULT_BACKLIGHT_MIN_DUTY_PCT,
                                 DEFAULT_BACKLIGHT_HYSTERESIS_MV, DEFAULT_POT_FULL_SCALE_MV };
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        *out = s_cfg.backlight;
        xSemaphoreGive(s_cfg_mutex);
    }
}