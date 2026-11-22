#include "config.h"
#include "oplog.h"
#include "cJSON.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static const char *TAG = "CONFIG";

/* Defaults used when the file is missing, invalid, or a value is out of range (RF7) */
#define DEFAULT_CONFIG_VERSION           1
#define DEFAULT_NODE_ID                  1036
#define DEFAULT_SAMPLING_PERIOD          2
#define DEFAULT_TELEMETRY_URI            ""
#define DEFAULT_TELEMETRY_TOPIC          "econode/1036/"
#define DEFAULT_BLE_UUID_BASE            "E0C0DE00-0000-4000-8000-00000000040C"
#define DEFAULT_NTP_SERVER               "pool.ntp.org"
#define DEFAULT_BACKLIGHT_PERIOD_MS      200
#define DEFAULT_BACKLIGHT_MIN_DUTY_PCT   5
#define DEFAULT_BACKLIGHT_HYSTERESIS_MV  100
#define DEFAULT_POT_FULL_SCALE_MV        3300

#define CONFIG_TMP_PATH                  "/sdcard/config.tmp"

typedef struct {
    uint8_t  config_version;              /* file format version, not a change counter */
    uint16_t node_id;
    uint32_t sampling_period_sec;
    char     telemetry_uri[128];
    char     telemetry_topic[64];
    char     ble_uuid_base[40];
    char     wifi_ssid[33];
    char     wifi_pass[65];
    char     ntp_server[64];
    backlight_config_t backlight;
} app_config_t;

static app_config_t s_cfg;
static SemaphoreHandle_t s_cfg_mutex = NULL;   /* protects s_cfg */
static SemaphoreHandle_t s_spi_mutex = NULL;   /* shared SPI bus (ADR 0002); NULL = no SD card */

ESP_EVENT_DEFINE_BASE(CONFIG_EVENT);

static void notify_config_changed(void) {
    /* Fails harmlessly if the default event loop does not exist yet */
    esp_event_post(CONFIG_EVENT, CONFIG_EVENT_CHANGED, NULL, 0, 0);
}

static void copy_string(char *dest, size_t dest_size, const char *src) {
    strncpy(dest, src, dest_size - 1);
    dest[dest_size - 1] = '\0';
}

static void load_defaults(void) {
    memset(&s_cfg, 0, sizeof(s_cfg));
    s_cfg.config_version = DEFAULT_CONFIG_VERSION;
    s_cfg.node_id = DEFAULT_NODE_ID;
    s_cfg.sampling_period_sec = DEFAULT_SAMPLING_PERIOD;
    copy_string(s_cfg.telemetry_uri, sizeof(s_cfg.telemetry_uri), DEFAULT_TELEMETRY_URI);
    copy_string(s_cfg.telemetry_topic, sizeof(s_cfg.telemetry_topic), DEFAULT_TELEMETRY_TOPIC);
    copy_string(s_cfg.ble_uuid_base, sizeof(s_cfg.ble_uuid_base), DEFAULT_BLE_UUID_BASE);
    copy_string(s_cfg.ntp_server, sizeof(s_cfg.ntp_server), DEFAULT_NTP_SERVER);
    s_cfg.backlight.period_ms         = DEFAULT_BACKLIGHT_PERIOD_MS;
    s_cfg.backlight.min_duty_pct      = DEFAULT_BACKLIGHT_MIN_DUTY_PCT;
    s_cfg.backlight.hysteresis_mv     = DEFAULT_BACKLIGHT_HYSTERESIS_MV;
    s_cfg.backlight.pot_full_scale_mv = DEFAULT_POT_FULL_SCALE_MV;
}

/* ---------- reading the file: every value is validated before it is applied (RF7) ---------- */

static void reject_value(const char *key, const char *why) {
    char msg[64];
    snprintf(msg, sizeof(msg), "Config '%s' rejected: %s", key, why);
    ESP_LOGW(TAG, "%s (default kept)", msg);
    oplog_log(OPLOG_LEVEL_WARN, OPLOG_CONFIG_VALUE_REJECTED, msg);
}

/* Absent key: keep the default silently. Wrong type or out of range: keep the default and log it. */
static bool get_ranged_int(const cJSON *obj, const char *key, int min, int max, int *out) {
    const cJSON *item = cJSON_GetObjectItem(obj, key);
    if (item == NULL) return false;
    if (!cJSON_IsNumber(item)) { reject_value(key, "not a number"); return false; }
    if (item->valueint < min || item->valueint > max) { reject_value(key, "out of range"); return false; }
    *out = item->valueint;
    return true;
}

/* Strings that do not fit are rejected instead of silently cut */
static void get_string(const cJSON *obj, const char *key, char *dest, size_t dest_size, bool allow_empty) {
    const cJSON *item = cJSON_GetObjectItem(obj, key);
    if (item == NULL) return;
    if (!cJSON_IsString(item)) { reject_value(key, "not a string"); return; }
    size_t len = strlen(item->valuestring);
    if (len >= dest_size) { reject_value(key, "too long"); return; }
    if (len == 0 && !allow_empty) { reject_value(key, "empty"); return; }
    copy_string(dest, dest_size, item->valuestring);
}

/* Called with s_cfg_mutex held */
static void apply_json_locked(const cJSON *root) {
    int v;
    if (get_ranged_int(root, "node_id", 1, 65535, &v))          s_cfg.node_id = (uint16_t)v;
    if (get_ranged_int(root, "sampling_period", 1, 3600, &v))   s_cfg.sampling_period_sec = (uint32_t)v;

    get_string(root, "telemetry_uri", s_cfg.telemetry_uri, sizeof(s_cfg.telemetry_uri), true);
    get_string(root, "telemetry_topic", s_cfg.telemetry_topic, sizeof(s_cfg.telemetry_topic), false);
    get_string(root, "ble_uuid_base", s_cfg.ble_uuid_base, sizeof(s_cfg.ble_uuid_base), false);
    get_string(root, "wifi_ssid", s_cfg.wifi_ssid, sizeof(s_cfg.wifi_ssid), true);
    get_string(root, "wifi_pass", s_cfg.wifi_pass, sizeof(s_cfg.wifi_pass), true);
    get_string(root, "ntp_server", s_cfg.ntp_server, sizeof(s_cfg.ntp_server), false);

    const cJSON *bl = cJSON_GetObjectItem(root, "backlight");
    if (bl != NULL && cJSON_IsObject(bl)) {
        if (get_ranged_int(bl, "period_ms", 50, 2000, &v))          s_cfg.backlight.period_ms = (uint16_t)v;
        if (get_ranged_int(bl, "min_duty_pct", 0, 50, &v))          s_cfg.backlight.min_duty_pct = (uint8_t)v;
        if (get_ranged_int(bl, "hysteresis_mv", 0, 500, &v))        s_cfg.backlight.hysteresis_mv = (uint16_t)v;
        if (get_ranged_int(bl, "pot_full_scale_mv", 500, 3300, &v)) s_cfg.backlight.pot_full_scale_mv = (uint16_t)v;
    } else if (bl != NULL) {
        reject_value("backlight", "not an object");
    }
}

/* ---------- writing the file ---------- */

/* Called with s_cfg_mutex held, so the JSON is a consistent snapshot of s_cfg */
static char *build_json_locked(void) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;
    cJSON_AddNumberToObject(root, "config_version", s_cfg.config_version);
    cJSON_AddNumberToObject(root, "node_id", s_cfg.node_id);
    cJSON_AddNumberToObject(root, "sampling_period", s_cfg.sampling_period_sec);
    cJSON_AddStringToObject(root, "telemetry_uri", s_cfg.telemetry_uri);
    cJSON_AddStringToObject(root, "telemetry_topic", s_cfg.telemetry_topic);
    cJSON_AddStringToObject(root, "ble_uuid_base", s_cfg.ble_uuid_base);
    cJSON_AddStringToObject(root, "wifi_ssid", s_cfg.wifi_ssid);
    cJSON_AddStringToObject(root, "wifi_pass", s_cfg.wifi_pass);
    cJSON_AddStringToObject(root, "ntp_server", s_cfg.ntp_server);
    cJSON *bl = cJSON_AddObjectToObject(root, "backlight");
    if (bl) {
        cJSON_AddNumberToObject(bl, "period_ms", s_cfg.backlight.period_ms);
        cJSON_AddNumberToObject(bl, "min_duty_pct", s_cfg.backlight.min_duty_pct);
        cJSON_AddNumberToObject(bl, "hysteresis_mv", s_cfg.backlight.hysteresis_mv);
        cJSON_AddNumberToObject(bl, "pot_full_scale_mv", s_cfg.backlight.pot_full_scale_mv);
    }
    char *json = cJSON_Print(root);
    cJSON_Delete(root);
    return json;
}

/* Atomic save: config.tmp -> fflush + fsync -> rename over config.json.
 * A power cut leaves either the old or the new file (config_init recovers config.tmp).
 * Frees the JSON text and wipes it first, because it contains the Wi-Fi password. */
static esp_err_t persist_json(char *json) {
    esp_err_t err;
    if (s_spi_mutex == NULL) {
        err = ESP_ERR_INVALID_STATE;                       /* no SD card */
    } else if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        err = ESP_ERR_TIMEOUT;
    } else {
        FILE *f = fopen(CONFIG_TMP_PATH, "w");
        bool ok = (f != NULL) && fputs(json, f) >= 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
        if (f != NULL && fclose(f) != 0) ok = false;
        if (ok) {
            unlink(ECONODE_CONFIG_FILE_PATH);
            ok = (rename(CONFIG_TMP_PATH, ECONODE_CONFIG_FILE_PATH) == 0);
        } else {
            unlink(CONFIG_TMP_PATH);
        }
        xSemaphoreGive(s_spi_mutex);
        err = ok ? ESP_OK : ESP_FAIL;
    }
    memset(json, 0, strlen(json));
    cJSON_free(json);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Config persisted to %s", ECONODE_CONFIG_FILE_PATH);
    } else {
        ESP_LOGE(TAG, "Config save failed: %s", esp_err_to_name(err));
        oplog_log(OPLOG_LEVEL_ERROR, OPLOG_CONFIG_SAVE_FAILED, "Config file could not be saved");
    }
    return err;
}

esp_err_t config_save_to_sd(void) {
    if (xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    char *json = build_json_locked();
    xSemaphoreGive(s_cfg_mutex);
    return json ? persist_json(json) : ESP_ERR_NO_MEM;
}

/* ---------- start-up ---------- */

/* Reads the whole file; called with the SPI mutex held. Caller frees the buffer. */
static char *read_file(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    char *buf = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long size = ftell(f);
        if (size > 0 && fseek(f, 0, SEEK_SET) == 0) {
            buf = malloc((size_t)size + 1);
            if (buf && fread(buf, 1, (size_t)size, f) == (size_t)size) {
                buf[size] = '\0';
            } else {
                free(buf);
                buf = NULL;
            }
        }
    }
    fclose(f);
    return buf;
}

esp_err_t config_init(SemaphoreHandle_t spi_mutex) {
    s_spi_mutex = spi_mutex;
    if (!s_cfg_mutex) {
        s_cfg_mutex = xSemaphoreCreateMutex();
        if (!s_cfg_mutex) return ESP_ERR_NO_MEM;
    }
    load_defaults();

    if (!s_spi_mutex) {
        ESP_LOGW(TAG, "No SD card: using default configuration");
        return ESP_OK;
    }
    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        ESP_LOGW(TAG, "SPI busy: using default configuration");
        return ESP_ERR_TIMEOUT;
    }

    /* A power cut between the unlink and the rename of a previous save leaves only config.tmp */
    struct stat st;
    if (stat(ECONODE_CONFIG_FILE_PATH, &st) != 0 && stat(CONFIG_TMP_PATH, &st) == 0) {
        rename(CONFIG_TMP_PATH, ECONODE_CONFIG_FILE_PATH);
    }

    if (stat(ECONODE_CONFIG_FILE_PATH, &st) != 0) {
        xSemaphoreGive(s_spi_mutex);
        ESP_LOGI(TAG, "Config file missing: creating %s with defaults", ECONODE_CONFIG_FILE_PATH);
        oplog_log(OPLOG_LEVEL_INFO, OPLOG_CONFIG_CREATED, "config.json missing: created with defaults");
        return config_save_to_sd();
    }

    char *text = read_file(ECONODE_CONFIG_FILE_PATH);
    xSemaphoreGive(s_spi_mutex);
    if (!text) {
        ESP_LOGE(TAG, "Could not read %s", ECONODE_CONFIG_FILE_PATH);
        oplog_log(OPLOG_LEVEL_ERROR, OPLOG_CONFIG_INVALID_JSON, "config.json unreadable: defaults in use");
        return ESP_FAIL;
    }

    cJSON *root = cJSON_Parse(text);
    memset(text, 0, strlen(text));                    /* the file contains the Wi-Fi password */
    free(text);
    if (!root) {
        ESP_LOGE(TAG, "Invalid JSON in config file: defaults in use");
        oplog_log(OPLOG_LEVEL_ERROR, OPLOG_CONFIG_INVALID_JSON, "config.json is not valid JSON: defaults in use");
        return ESP_ERR_INVALID_STATE;
    }

    /* The format version is checked BEFORE anything is applied: a file in an unknown
     * format is rejected as a whole and the defaults stay in use */
    const cJSON *ver = cJSON_GetObjectItem(root, "config_version");
    if (!ver || !cJSON_IsNumber(ver) || ver->valueint != DEFAULT_CONFIG_VERSION) {
        ESP_LOGE(TAG, "Unsupported or missing config_version: defaults in use");
        oplog_log(OPLOG_LEVEL_ERROR, OPLOG_CONFIG_BAD_VERSION, "config_version unsupported: defaults in use");
        cJSON_Delete(root);
        return ESP_ERR_INVALID_VERSION;
    }

    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    s_cfg.config_version = (uint8_t)ver->valueint;
    apply_json_locked(root);
    uint16_t node_id = s_cfg.node_id;
    uint32_t period = s_cfg.sampling_period_sec;
    xSemaphoreGive(s_cfg_mutex);
    cJSON_Delete(root);

    ESP_LOGI(TAG, "Configuration enforced: node=%u, period=%lu s", node_id, (unsigned long)period);
    return ESP_OK;
}

/* ---------- getters: always through the mutex, never a cached copy ---------- */

static esp_err_t get_string_field(char *dest, size_t max_len, const char *field) {
    if (!dest || max_len == 0) return ESP_ERR_INVALID_ARG;
    if (!s_cfg_mutex || xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    copy_string(dest, max_len, field);
    xSemaphoreGive(s_cfg_mutex);
    return ESP_OK;
}

uint8_t config_get_version(void) {
    return s_cfg.config_version;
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

esp_err_t config_get_telemetry_uri(char *dest, size_t max_len)   { return get_string_field(dest, max_len, s_cfg.telemetry_uri); }
esp_err_t config_get_telemetry_topic(char *dest, size_t max_len) { return get_string_field(dest, max_len, s_cfg.telemetry_topic); }
esp_err_t config_get_ble_uuid_base(char *dest, size_t max_len)   { return get_string_field(dest, max_len, s_cfg.ble_uuid_base); }
esp_err_t config_get_wifi_ssid(char *dest, size_t max_len)       { return get_string_field(dest, max_len, s_cfg.wifi_ssid); }
esp_err_t config_get_wifi_pass(char *dest, size_t max_len)       { return get_string_field(dest, max_len, s_cfg.wifi_pass); }
esp_err_t config_get_ntp_server(char *dest, size_t max_len)      { return get_string_field(dest, max_len, s_cfg.ntp_server); }

bool config_has_valid_wifi(void) {
    bool valid = false;
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        valid = (strlen(s_cfg.wifi_ssid) > 0);
        xSemaphoreGive(s_cfg_mutex);
    }
    return valid;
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

/* ---------- setters: validate, update under the mutex, persist, then notify (ADR 0011) ---------- */

esp_err_t config_set_sampling_period(uint32_t period_sec) {
    if (period_sec < 1 || period_sec > 3600) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    s_cfg.sampling_period_sec = period_sec;
    char *json = build_json_locked();
    xSemaphoreGive(s_cfg_mutex);
    esp_err_t err = json ? persist_json(json) : ESP_ERR_NO_MEM;
    notify_config_changed();                               /* applied in RAM even if the SD failed */
    return err;
}

esp_err_t config_set_wifi(const char *ssid, const char *pass) {
    if (!ssid || !pass) return ESP_ERR_INVALID_ARG;
    if (strlen(ssid) == 0 || strlen(ssid) >= sizeof(s_cfg.wifi_ssid) || strlen(pass) >= sizeof(s_cfg.wifi_pass)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    copy_string(s_cfg.wifi_ssid, sizeof(s_cfg.wifi_ssid), ssid);
    copy_string(s_cfg.wifi_pass, sizeof(s_cfg.wifi_pass), pass);
    char *json = build_json_locked();
    xSemaphoreGive(s_cfg_mutex);
    esp_err_t err = json ? persist_json(json) : ESP_ERR_NO_MEM;
    notify_config_changed();
    return err;
}