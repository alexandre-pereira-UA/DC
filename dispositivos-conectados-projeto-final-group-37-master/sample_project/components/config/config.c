#include "config.h"
#include "oplog.h"
#include "cJSON.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static const char *TAG = "CONFIG";

#define DEFAULT_CONFIG_VERSION           1
#define DEFAULT_NODE_ID                  1036
#define DEFAULT_SAMPLING_PERIOD          2
#define DEFAULT_TELEMETRY_URI            ""
#define DEFAULT_TELEMETRY_TOPIC          "econode/1036/"
#define DEFAULT_BLE_UUID_BASE            "E0C0DE00-0000-4000-8000-00000000040C"
#define DEFAULT_NTP_SERVER               "pool.ntp.org"
#define DEFAULT_BACKLIGHT_PERIOD_MS      500
#define DEFAULT_BACKLIGHT_MIN_DUTY_PCT   5
#define DEFAULT_BACKLIGHT_HYSTERESIS_MV  100
#define DEFAULT_POT_FULL_SCALE_MV        3300
#define DEFAULT_BACKLIGHT_SCREEN_TIMEOUT_S 0

#define DEFAULT_POWER_CAPACITY_MAH       1000    
#define DEFAULT_POWER_START_PCT          100
#define DEFAULT_POWER_TIME_SCALE         1

#define CONFIG_TMP_PATH                  "/sdcard/config.tmp"
#define CONFIG_BAK_PATH                  "/sdcard/config.bak"     
#define CONFIG_BAK_TMP_PATH              "/sdcard/configbk.tmp"

#define NETWORK_TRIAL_MS                 60000  
#define SUBMIT_MAX_LEN                   1024
#define CMD_QUEUE_LEN                    4

#define DEFAULT_CONFIG_VERSION           1
#define CONFIG_ECHO_FORMAT_VERSION       1   

typedef struct {
    uint8_t  config_version;
    uint16_t node_id;
    uint32_t sampling_period_sec;
    char     telemetry_uri[128];
    char     telemetry_topic[64];
    char     ble_uuid_base[40];
    char     wifi_ssid[33];
    char     wifi_pass[65];
    char     ntp_server[64];
    char     coap_psk_identity[65];  
    char     coap_psk_key[65];        
    backlight_config_t backlight;
    power_config_t power;
} app_config_t;

typedef enum { CMD_SUBMIT, CMD_CONFIRM, CMD_WAKE, CMD_RELOAD } cmd_type_t;

typedef struct {
    cmd_type_t      type;
    config_source_t src;
    char           *json;             
} config_cmd_t;

static app_config_t s_cfg;
static SemaphoreHandle_t s_cfg_mutex = NULL;     
static SemaphoreHandle_t s_commit_mutex = NULL;  
static SemaphoreHandle_t s_spi_mutex = NULL;
static SemaphoreHandle_t s_reload_spi = NULL;   
static QueueHandle_t s_cmd_queue = NULL;
static TaskHandle_t s_task = NULL;

static bool s_trial_active = false;
static int64_t s_trial_deadline_us = 0;

static config_source_t s_last_src = CONFIG_SRC_FILE;
static const char *s_last_result = "loaded";
static char s_last_reason[64] = "";

static const char *const SOURCE_NAMES[] = { "file", "ble", "telemetry", "rollback" };

ESP_EVENT_DEFINE_BASE(CONFIG_EVENT);


// Envia um aviso de mudança nas definições.
static void post_event(int32_t id) {
    esp_event_post(CONFIG_EVENT, id, NULL, 0, pdMS_TO_TICKS(100));
}

// Copia texto sem ultrapassar o espaço disponível.
static void copy_string(char *dest, size_t dest_size, const char *src) {
    strncpy(dest, src, dest_size - 1);
    dest[dest_size - 1] = '\0';
}

// Guarda o resultado da última alteração às definições.
static void set_last(config_source_t src, const char *result, const char *reason) {
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    s_last_src = src;
    s_last_result = result;
    copy_string(s_last_reason, sizeof(s_last_reason), reason ? reason : "");
    xSemaphoreGive(s_cfg_mutex);
}

// Preenche as definições com os valores iniciais.
static void load_defaults(app_config_t *c) {
    memset(c, 0, sizeof(*c));
    c->config_version = DEFAULT_CONFIG_VERSION;
    c->node_id = DEFAULT_NODE_ID;
    c->sampling_period_sec = DEFAULT_SAMPLING_PERIOD;
    copy_string(c->telemetry_uri, sizeof(c->telemetry_uri), DEFAULT_TELEMETRY_URI);
    copy_string(c->telemetry_topic, sizeof(c->telemetry_topic), DEFAULT_TELEMETRY_TOPIC);
    copy_string(c->ble_uuid_base, sizeof(c->ble_uuid_base), DEFAULT_BLE_UUID_BASE);
    copy_string(c->ntp_server, sizeof(c->ntp_server), DEFAULT_NTP_SERVER);
    c->backlight.period_ms         = DEFAULT_BACKLIGHT_PERIOD_MS;
    c->backlight.min_duty_pct      = DEFAULT_BACKLIGHT_MIN_DUTY_PCT;
    c->backlight.hysteresis_mv     = DEFAULT_BACKLIGHT_HYSTERESIS_MV;
    c->backlight.pot_full_scale_mv = DEFAULT_POT_FULL_SCALE_MV;
    c->backlight.screen_timeout_s  = DEFAULT_BACKLIGHT_SCREEN_TIMEOUT_S;
    c->power = (power_config_t){ .simulated = false, .capacity_mah = DEFAULT_POWER_CAPACITY_MAH,
                                 .start_pct = DEFAULT_POWER_START_PCT, .time_scale = DEFAULT_POWER_TIME_SCALE,
                                 .base_ma = 0, .wifi_ma = 0, .ble_ma = 0 };   
}


// Verifica se o endereço usa um tipo de ligação aceite.
static bool uri_scheme_ok(const char *uri) {
    static const char *const schemes[] = { "mqtt://", "ws://", "coap://", "coaps://" };
    for (size_t i = 0; i < sizeof(schemes) / sizeof(schemes[0]); i++) {
        size_t n = strlen(schemes[i]);
        if (strncmp(uri, schemes[i], n) == 0) return strlen(uri) > n;
    }
    return false;
}

// Verifica se um valor inteiro está dentro dos limites.
static const char *check_int(const cJSON *it, int min, int max, int *out) {
    if (!cJSON_IsNumber(it)) return "not a number";
    double d = it->valuedouble;
    if (d != (double)(int)d) return "not an integer";
    if (d < min || d > max) return "out of range";
    *out = (int)d;
    return NULL;
}

// Verifica se um número está dentro dos limites.
static const char *check_num(const cJSON *it, double min, double max, double *out) {
    if (!cJSON_IsNumber(it)) return "not a number";
    if (it->valuedouble < min || it->valuedouble > max) return "out of range";
    *out = it->valuedouble;
    return NULL;
}

// Verifica se um texto tem o formato e o tamanho esperados.
static const char *check_str(const cJSON *it, size_t cap, bool allow_empty, const char **out) {
    if (!cJSON_IsString(it)) return "not a string";
    size_t len = strlen(it->valuestring);
    if (len >= cap) return "too long";
    if (len == 0 && !allow_empty) return "empty";
    *out = it->valuestring;
    return NULL;
}


// Regista um erro no campo ou guarda a explicação para quem enviou os dados.
static bool field_error(bool strict, const char *key, const char *err, char *why, size_t why_len) {
    if (strict) {
        if (why) snprintf(why, why_len, "%s: %s", key, err);
        return false;
    }
    char msg[64];
    snprintf(msg, sizeof(msg), "Config '%s' rejected: %s", key, err);
    ESP_LOGW(TAG, "%s (default kept)", msg);
    oplog_log(OPLOG_LEVEL_WARN, OPLOG_CONFIG_VALUE_REJECTED, msg);
    return true;
}

// Lê e valida as definições da luz do ecrã.
static bool apply_backlight(const cJSON *obj, backlight_config_t *b, bool strict, char *why, size_t why_len) {
    const cJSON *it;
    cJSON_ArrayForEach(it, obj) {
        const char *k = it->string;
        const char *err = NULL;
        int v = 0;
        if (k == NULL) continue;
        if      (strcmp(k, "period_ms") == 0)         { err = check_int(it, 50, 2000, &v);  if (!err) b->period_ms = (uint16_t)v; }
        else if (strcmp(k, "min_duty_pct") == 0)      { err = check_int(it, 0, 50, &v);     if (!err) b->min_duty_pct = (uint8_t)v; }
        else if (strcmp(k, "hysteresis_mv") == 0)     { err = check_int(it, 0, 500, &v);    if (!err) b->hysteresis_mv = (uint16_t)v; }
        else if (strcmp(k, "pot_full_scale_mv") == 0) { err = check_int(it, 500, 3300, &v); if (!err) b->pot_full_scale_mv = (uint16_t)v; }
        else if (strcmp(k, "screen_timeout_s") == 0)  { err = check_int(it, 0, 65535, &v); if (!err) b->screen_timeout_s = (uint16_t)v; }        else if (strict)                              { err = "unknown key"; }
        if (err && !field_error(strict, k, err, why, why_len)) return false;
    }
    return true;
}


// Lê e valida as definições de energia.
static bool apply_power(const cJSON *obj, power_config_t *p, bool strict, char *why, size_t why_len) {
    const cJSON *it;
    cJSON_ArrayForEach(it, obj) {
        const char *k = it->string;
        const char *err = NULL;
        int v = 0;
        double d = 0;
        if (k == NULL) continue;
        if (strcmp(k, "source") == 0) {
            if (!cJSON_IsString(it)) err = "not a string";
            else if (strcmp(it->valuestring, "usb") == 0) p->simulated = false;
            else if (strcmp(it->valuestring, "simulated") == 0) p->simulated = true;
            else err = "must be usb or simulated";
        }
        else if (strcmp(k, "capacity_mah") == 0) { err = check_int(it, 1, 20000, &v); if (!err) p->capacity_mah = (uint16_t)v; }
        else if (strcmp(k, "start_pct") == 0)    { err = check_int(it, 1, 100, &v);   if (!err) p->start_pct = (uint8_t)v; }
        else if (strcmp(k, "time_scale") == 0)   { err = check_int(it, 1, 3600, &v);  if (!err) p->time_scale = (uint16_t)v; }
        else if (strcmp(k, "base_ma") == 0)      { err = check_num(it, 0, 500, &d);   if (!err) p->base_ma = (float)d; }
        else if (strcmp(k, "wifi_ma") == 0)      { err = check_num(it, 0, 500, &d);   if (!err) p->wifi_ma = (float)d; }
        else if (strcmp(k, "ble_ma") == 0)       { err = check_num(it, 0, 500, &d);   if (!err) p->ble_ma = (float)d; }
        else if (strict)                         { err = "unknown key"; }
        if (err && !field_error(strict, k, err, why, why_len)) return false;
    }
    return true;
}


// Lê e valida os campos recebidos para as definições.
static bool apply_fields(const cJSON *root, app_config_t *c, bool strict, char *why, size_t why_len) {
    const cJSON *it;
    cJSON_ArrayForEach(it, root) {
        const char *k = it->string;
        const char *err = NULL;
        const char *s = NULL;
        int v = 0;
        if (k == NULL) continue;

        if (strcmp(k, "config_version") == 0) {
            continue;                                         
        } else if (strcmp(k, "node_id") == 0) {
            if (strict) err = "read-only";
            else { err = check_int(it, 1, 65535, &v); if (!err) c->node_id = (uint16_t)v; }
        } else if (strcmp(k, "telemetry_topic") == 0) {
            if (strict) err = "read-only";
            else { err = check_str(it, sizeof(c->telemetry_topic), false, &s); if (!err) copy_string(c->telemetry_topic, sizeof(c->telemetry_topic), s); }
        } else if (strcmp(k, "ble_uuid_base") == 0) {
            if (strict) err = "read-only";
            else { err = check_str(it, sizeof(c->ble_uuid_base), false, &s); if (!err) copy_string(c->ble_uuid_base, sizeof(c->ble_uuid_base), s); }
        } else if (strcmp(k, "sampling_period") == 0) {
            err = check_int(it, 1, 3600, &v);
            if (!err) c->sampling_period_sec = (uint32_t)v;
        } else if (strcmp(k, "telemetry_uri") == 0) {
            err = check_str(it, sizeof(c->telemetry_uri), !strict, &s);
            if (!err && s[0] != '\0' && !uri_scheme_ok(s)) err = "unsupported scheme";
            if (!err) copy_string(c->telemetry_uri, sizeof(c->telemetry_uri), s);
        } else if (strcmp(k, "wifi_ssid") == 0) {
            err = check_str(it, sizeof(c->wifi_ssid), !strict, &s);
            if (!err) copy_string(c->wifi_ssid, sizeof(c->wifi_ssid), s);
        } else if (strcmp(k, "wifi_pass") == 0) {
            err = check_str(it, sizeof(c->wifi_pass), true, &s);
            if (!err && s[0] != '\0' && (strlen(s) < 8 || strlen(s) > 63)) err = "WPA2 needs 8..63 chars";
            if (!err) copy_string(c->wifi_pass, sizeof(c->wifi_pass), s);
        } else if (strcmp(k, "ntp_server") == 0) {
            err = check_str(it, sizeof(c->ntp_server), false, &s);
            if (!err) copy_string(c->ntp_server, sizeof(c->ntp_server), s);
        } else if (strcmp(k, "coap_psk_identity") == 0) {
            err = check_str(it, sizeof(c->coap_psk_identity), true, &s);
            if (!err) copy_string(c->coap_psk_identity, sizeof(c->coap_psk_identity), s);
        } else if (strcmp(k, "coap_psk_key") == 0) {
            err = check_str(it, sizeof(c->coap_psk_key), true, &s);
            if (!err) copy_string(c->coap_psk_key, sizeof(c->coap_psk_key), s);
        } else if (strcmp(k, "backlight") == 0) {
            if (!cJSON_IsObject(it)) err = "not an object";
            else if (!apply_backlight(it, &c->backlight, strict, why, why_len)) return false;
        } else if (strcmp(k, "power") == 0) {                                   
            if (!cJSON_IsObject(it)) err = "not an object";
            else if (!apply_power(it, &c->power, strict, why, why_len)) return false;
        } else if (strict) {
            err = "unknown key";
        }

        if (err && !field_error(strict, k, err, why, why_len)) return false;
    }
    return true;
}

// Verifica se as definições de telemetria e CoAP combinam.
static const char *check_consistency(const app_config_t *c) {
    if (strncmp(c->telemetry_uri, "coaps://", 8) == 0 &&
        (c->coap_psk_identity[0] == '\0' || c->coap_psk_key[0] == '\0')) {
        return "coaps:// needs coap_psk_identity and coap_psk_key";
    }
    return NULL;
}

// Verifica se as definições de rede mudaram.
static bool network_differs(const app_config_t *a, const app_config_t *b) {
    return strcmp(a->wifi_ssid, b->wifi_ssid) != 0 ||
           strcmp(a->wifi_pass, b->wifi_pass) != 0 ||
           strcmp(a->telemetry_uri, b->telemetry_uri) != 0 ||
           strcmp(a->coap_psk_identity, b->coap_psk_identity) != 0 ||
           strcmp(a->coap_psk_key, b->coap_psk_key) != 0;
}

// Copia as definições de rede de uma configuração para outra.
static void copy_network(app_config_t *dst, const app_config_t *src) {
    memcpy(dst->wifi_ssid, src->wifi_ssid, sizeof(dst->wifi_ssid));
    memcpy(dst->wifi_pass, src->wifi_pass, sizeof(dst->wifi_pass));
    memcpy(dst->telemetry_uri, src->telemetry_uri, sizeof(dst->telemetry_uri));
    memcpy(dst->coap_psk_identity, src->coap_psk_identity, sizeof(dst->coap_psk_identity));
    memcpy(dst->coap_psk_key, src->coap_psk_key, sizeof(dst->coap_psk_key));
}


// Acrescenta as definições de energia a um objeto JSON.
static void add_power_json(cJSON *root, const power_config_t *p) {
    cJSON *pw = cJSON_AddObjectToObject(root, "power");
    if (!pw) return;
    cJSON_AddStringToObject(pw, "source", p->simulated ? "simulated" : "usb");
    cJSON_AddNumberToObject(pw, "capacity_mah", p->capacity_mah);
    cJSON_AddNumberToObject(pw, "start_pct", p->start_pct);
    cJSON_AddNumberToObject(pw, "time_scale", p->time_scale);
    cJSON_AddNumberToObject(pw, "base_ma", p->base_ma);
    cJSON_AddNumberToObject(pw, "wifi_ma", p->wifi_ma);
    cJSON_AddNumberToObject(pw, "ble_ma", p->ble_ma);
}

// Cria um JSON com todas as definições.
static char *build_json(const app_config_t *c) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;
    cJSON_AddNumberToObject(root, "config_version", c->config_version);
    cJSON_AddNumberToObject(root, "node_id", c->node_id);
    cJSON_AddNumberToObject(root, "sampling_period", c->sampling_period_sec);
    cJSON_AddStringToObject(root, "telemetry_uri", c->telemetry_uri);
    cJSON_AddStringToObject(root, "telemetry_topic", c->telemetry_topic);
    cJSON_AddStringToObject(root, "ble_uuid_base", c->ble_uuid_base);
    cJSON_AddStringToObject(root, "wifi_ssid", c->wifi_ssid);
    cJSON_AddStringToObject(root, "wifi_pass", c->wifi_pass);
    cJSON_AddStringToObject(root, "ntp_server", c->ntp_server);
    cJSON_AddStringToObject(root, "coap_psk_identity", c->coap_psk_identity);
    cJSON_AddStringToObject(root, "coap_psk_key", c->coap_psk_key);
    cJSON *bl = cJSON_AddObjectToObject(root, "backlight");
    if (bl) {
        cJSON_AddNumberToObject(bl, "period_ms", c->backlight.period_ms);
        cJSON_AddNumberToObject(bl, "min_duty_pct", c->backlight.min_duty_pct);
        cJSON_AddNumberToObject(bl, "hysteresis_mv", c->backlight.hysteresis_mv);
        cJSON_AddNumberToObject(bl, "pot_full_scale_mv", c->backlight.pot_full_scale_mv);
        cJSON_AddNumberToObject(bl, "screen_timeout_s", c->backlight.screen_timeout_s);
    }
    add_power_json(root, &c->power);
    char *json = cJSON_Print(root);
    cJSON_Delete(root);
    return json;
}

// Guarda o JSON num ficheiro através de um ficheiro temporário.
static esp_err_t persist_json_to(char *json, const char *path, const char *tmp_path) {
    esp_err_t err;
    if (s_spi_mutex == NULL) {
        err = ESP_ERR_INVALID_STATE;
    } else if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        err = ESP_ERR_TIMEOUT;
    } else {
        FILE *f = fopen(tmp_path, "w");
        bool ok = (f != NULL) && fputs(json, f) >= 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
        if (f != NULL && fclose(f) != 0) ok = false;
        if (ok) {
            unlink(path);
            ok = (rename(tmp_path, path) == 0);
        } else {
            unlink(tmp_path);
        }
        xSemaphoreGive(s_spi_mutex);
        err = ok ? ESP_OK : ESP_FAIL;
    }
    memset(json, 0, strlen(json));
    cJSON_free(json);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Saving %s failed: %s", path, esp_err_to_name(err));
        oplog_log(OPLOG_LEVEL_ERROR, OPLOG_CONFIG_SAVE_FAILED, "Config file could not be saved");
    }
    return err;
}

// Apaga um ficheiro enquanto o cartão está disponível.
static void remove_file(const char *path) {
    if (s_spi_mutex && xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) == pdTRUE) {
        unlink(path);
        xSemaphoreGive(s_spi_mutex);
    }
}

// Lê todo o conteúdo de um ficheiro.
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

// Guarda as novas definições e avisa o sistema da mudança.
static esp_err_t commit_candidate(const app_config_t *cand, config_source_t src,
                                  const char *result, const char *reason) {
    xSemaphoreTake(s_commit_mutex, portMAX_DELAY);
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    bool net_changed = network_differs(&s_cfg, cand);
    bool had_network = s_cfg.wifi_ssid[0] != '\0' && uri_scheme_ok(s_cfg.telemetry_uri);
    bool start_trial = net_changed && had_network && src != CONFIG_SRC_ROLLBACK;
    char *bak_json = (start_trial && !s_trial_active) ? build_json(&s_cfg) : NULL;
    bool need_bak = start_trial && !s_trial_active;
    char *new_json = build_json(cand);
    xSemaphoreGive(s_cfg_mutex);

    esp_err_t err = (new_json == NULL || (need_bak && bak_json == NULL)) ? ESP_ERR_NO_MEM : ESP_OK;
    if (err == ESP_OK && need_bak) {
        err = persist_json_to(bak_json, CONFIG_BAK_PATH, CONFIG_BAK_TMP_PATH);
        bak_json = NULL;                                  
    }
    if (err == ESP_OK) {
        err = persist_json_to(new_json, ECONODE_CONFIG_FILE_PATH, CONFIG_TMP_PATH);
        new_json = NULL;
    }
    if (bak_json) { memset(bak_json, 0, strlen(bak_json)); cJSON_free(bak_json); }
    if (new_json) { memset(new_json, 0, strlen(new_json)); cJSON_free(new_json); }

    if (err == ESP_OK) {
        xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
        s_cfg = *cand;
        if (start_trial) {
            s_trial_active = true;
            s_trial_deadline_us = esp_timer_get_time() + (int64_t)NETWORK_TRIAL_MS * 1000;
        }
        s_last_src = src;
        s_last_result = result;
        copy_string(s_last_reason, sizeof(s_last_reason), reason ? reason : "");
        xSemaphoreGive(s_cfg_mutex);

        ESP_LOGI(TAG, "Config changed by %s%s", SOURCE_NAMES[src],
                 start_trial ? ": network trial, 60 s to reach the server" : "");
        if (start_trial) {
            oplog_log(OPLOG_LEVEL_INFO, OPLOG_CONFIG_TRIAL_STARTED, "New network config: 60 s trial");
            config_cmd_t wake = { .type = CMD_WAKE };
            xQueueSend(s_cmd_queue, &wake, 0);            
        }
        post_event(CONFIG_EVENT_CHANGED);
    }
    xSemaphoreGive(s_commit_mutex);
    return err;
}

// Valida e aplica um JSON recebido.
static void handle_submit(char *json, config_source_t src) {
    char why[64] = "";
    cJSON *root = cJSON_Parse(json);
    memset(json, 0, strlen(json));                        
    free(json);

    app_config_t cand, before;
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    cand = s_cfg;
    xSemaphoreGive(s_cfg_mutex);
    before = cand;

    bool ok = (root != NULL && cJSON_IsObject(root));
    if (!ok) snprintf(why, sizeof(why), "invalid JSON");
    if (ok) ok = apply_fields(root, &cand, true, why, sizeof(why));
    cJSON_Delete(root);
    if (ok) {
        const char *e = check_consistency(&cand);
        if (e) { ok = false; snprintf(why, sizeof(why), "%s", e); }
    }

    if (!ok) {
        ESP_LOGW(TAG, "Remote config rejected: %s", why);
        oplog_log(OPLOG_LEVEL_WARN, OPLOG_CONFIG_REMOTE_REJECTED, "Remote config rejected");
        set_last(src, "rejected", why);
        post_event(CONFIG_EVENT_STATE);                   
    } else if (memcmp(&cand, &before, sizeof(cand)) == 0) {
        set_last(src, "unchanged", "");
        post_event(CONFIG_EVENT_STATE);
    } else if (commit_candidate(&cand, src, "applied", "") == ESP_OK) {
        oplog_log(OPLOG_LEVEL_INFO, OPLOG_CONFIG_REMOTE_APPLIED, "Remote config applied");
    } else {
        set_last(src, "rejected", "could not be saved");
        post_event(CONFIG_EVENT_STATE);
    }
    memset(&cand, 0, sizeof(cand));
    memset(&before, 0, sizeof(before));
}

// Termina o ensaio de rede e apaga a cópia anterior.
static void finish_trial(void) {
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    s_trial_active = false;
    xSemaphoreGive(s_cfg_mutex);
    remove_file(CONFIG_BAK_PATH);
}

// Confirma o ensaio quando o servidor é alcançado.
static void do_confirm(void) {
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    bool was_active = s_trial_active;
    xSemaphoreGive(s_cfg_mutex);
    if (!was_active) return;

    finish_trial();
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    s_last_result = "confirmed";
    s_last_reason[0] = '\0';
    xSemaphoreGive(s_cfg_mutex);
    ESP_LOGI(TAG, "New network config confirmed (server reached)");
    oplog_log(OPLOG_LEVEL_INFO, OPLOG_CONFIG_CONFIRMED, "Network config confirmed");
    post_event(CONFIG_EVENT_STATE);
}

// Repõe as definições de rede anteriores se o ensaio falhar.
static void do_rollback(void) {
    ESP_LOGW(TAG, "Server not reached in %d s: rolling back the network config", NETWORK_TRIAL_MS / 1000);

    char *text = NULL;
    if (s_spi_mutex && xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) == pdTRUE) {
        text = read_file(CONFIG_BAK_PATH);
        xSemaphoreGive(s_spi_mutex);
    }
    cJSON *root = text ? cJSON_Parse(text) : NULL;
    if (text) { memset(text, 0, strlen(text)); free(text); }
    if (root == NULL) {
        ESP_LOGE(TAG, "config.bak missing or invalid: keeping the current config");
        oplog_log(OPLOG_LEVEL_ERROR, OPLOG_CONFIG_ROLLED_BACK, "Rollback impossible: no valid config.bak");
        finish_trial();
        return;
    }

    app_config_t prev, cand;
    load_defaults(&prev);
    apply_fields(root, &prev, false, NULL, 0);
    cJSON_Delete(root);

    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    cand = s_cfg;
    xSemaphoreGive(s_cfg_mutex);
    copy_network(&cand, &prev);
    memset(&prev, 0, sizeof(prev));

    finish_trial();
    if (commit_candidate(&cand, CONFIG_SRC_ROLLBACK, "rolled_back", "no server connection in 60 s") == ESP_OK) {
        oplog_log(OPLOG_LEVEL_WARN, OPLOG_CONFIG_ROLLED_BACK, "Network config rolled back");
    }
    memset(&cand, 0, sizeof(cand));
}

// Volta a ler as definições quando o cartão é inserido.
static void reload_from_sd(void) {
    if (s_spi_mutex != NULL || s_reload_spi == NULL) return;     
    ESP_LOGI(TAG, "microSD inserted after boot: reading %s", ECONODE_CONFIG_FILE_PATH);
    esp_err_t err = config_init(s_reload_spi);
    oplog_log(err == ESP_OK ? OPLOG_LEVEL_INFO : OPLOG_LEVEL_WARN, OPLOG_CONFIG_RELOADED,
              err == ESP_OK ? "SD inserted: config.json loaded" : "SD inserted: config.json invalid, defaults in use");
    post_event(CONFIG_EVENT_CHANGED);
}

// Processa comandos e verifica se o ensaio de rede terminou.
static void config_task(void *arg) {
    (void)arg;
    for (;;) {
        TickType_t wait = portMAX_DELAY;
        xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
        if (s_trial_active) {
            int64_t left_us = s_trial_deadline_us - esp_timer_get_time();
            wait = (left_us <= 0) ? 0 : pdMS_TO_TICKS(left_us / 1000) + 1;
        }
        xSemaphoreGive(s_cfg_mutex);

        config_cmd_t cmd;
        if (xQueueReceive(s_cmd_queue, &cmd, wait) == pdTRUE) {
            if (cmd.type == CMD_SUBMIT)       handle_submit(cmd.json, cmd.src);
            else if (cmd.type == CMD_CONFIRM) do_confirm();
            else if (cmd.type == CMD_RELOAD)  reload_from_sd();
        }

        xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
        bool expired = s_trial_active && esp_timer_get_time() >= s_trial_deadline_us;
        xSemaphoreGive(s_cfg_mutex);
        if (expired) do_rollback();
    }
}


// Guarda as definições atuais no cartão SD.
esp_err_t config_save_to_sd(void) {
    if (xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    char *json = build_json(&s_cfg);
    xSemaphoreGive(s_cfg_mutex);
    return json ? persist_json_to(json, ECONODE_CONFIG_FILE_PATH, CONFIG_TMP_PATH) : ESP_ERR_NO_MEM;
}

// Prepara as definições, a fila de comandos e a tarefa de gestão.
esp_err_t config_init(SemaphoreHandle_t spi_mutex) {
    s_spi_mutex = spi_mutex;
    if (!s_cfg_mutex) s_cfg_mutex = xSemaphoreCreateMutex();
    if (!s_commit_mutex) s_commit_mutex = xSemaphoreCreateMutex();
    if (!s_cmd_queue) s_cmd_queue = xQueueCreate(CMD_QUEUE_LEN, sizeof(config_cmd_t));
    if (!s_cfg_mutex || !s_commit_mutex || !s_cmd_queue) return ESP_ERR_NO_MEM;
    if (!s_task && xTaskCreate(config_task, "config_task", 6144, NULL, 2, &s_task) != pdPASS) return ESP_FAIL;

    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    load_defaults(&s_cfg);
    xSemaphoreGive(s_cfg_mutex);

    if (!s_spi_mutex) {
        ESP_LOGW(TAG, "No SD card: using default configuration");
        return ESP_OK;
    }
    if (xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        ESP_LOGW(TAG, "SPI busy: using default configuration");
        return ESP_ERR_TIMEOUT;
    }

    struct stat st;
    if (stat(ECONODE_CONFIG_FILE_PATH, &st) != 0 && stat(CONFIG_TMP_PATH, &st) == 0) {
        ESP_LOGW(TAG, "config.json missing: recovered from config.tmp (interrupted write)");
        rename(CONFIG_TMP_PATH, ECONODE_CONFIG_FILE_PATH);
    }
    if (stat(CONFIG_BAK_PATH, &st) != 0 && stat(CONFIG_BAK_TMP_PATH, &st) == 0) {
        rename(CONFIG_BAK_TMP_PATH, CONFIG_BAK_PATH);
    }
    bool bak_found = (stat(CONFIG_BAK_PATH, &st) == 0);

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
    memset(text, 0, strlen(text));
    free(text);
    if (!root) {
        ESP_LOGE(TAG, "Invalid JSON in config file: defaults in use");
        oplog_log(OPLOG_LEVEL_ERROR, OPLOG_CONFIG_INVALID_JSON, "config.json is not valid JSON: defaults in use");
        return ESP_ERR_INVALID_STATE;
    }

    const cJSON *ver = cJSON_GetObjectItem(root, "config_version");
    if (!ver || !cJSON_IsNumber(ver) || ver->valueint != DEFAULT_CONFIG_VERSION) {
        ESP_LOGE(TAG, "Unsupported or missing config_version: defaults in use");
        oplog_log(OPLOG_LEVEL_ERROR, OPLOG_CONFIG_BAD_VERSION, "config_version unsupported: defaults in use");
        cJSON_Delete(root);
        return ESP_ERR_INVALID_VERSION;
    }

    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    apply_fields(root, &s_cfg, false, NULL, 0);
    const char *inconsistent = check_consistency(&s_cfg);
    if (bak_found) {
        s_trial_active = true;
        s_trial_deadline_us = esp_timer_get_time() + (int64_t)NETWORK_TRIAL_MS * 1000;
    }
    uint16_t node_id = s_cfg.node_id;
    uint32_t period = s_cfg.sampling_period_sec;
    xSemaphoreGive(s_cfg_mutex);
    cJSON_Delete(root);

    if (inconsistent) {
        ESP_LOGW(TAG, "Config: %s", inconsistent);
        oplog_log(OPLOG_LEVEL_WARN, OPLOG_CONFIG_VALUE_REJECTED, inconsistent);
    }
    if (bak_found) {
        ESP_LOGW(TAG, "Unconfirmed network change found: 60 s trial before rollback");
        config_cmd_t wake = { .type = CMD_WAKE };
        xQueueSend(s_cmd_queue, &wake, 0);
    }
    ESP_LOGI(TAG, "Configuration enforced: node=%u, period=%lu s", node_id, (unsigned long)period);
    return ESP_OK;
}


// Copia um texto das definições para o destino indicado.
static esp_err_t get_string_field(char *dest, size_t max_len, const char *field) {
    if (!dest || max_len == 0) return ESP_ERR_INVALID_ARG;
    if (!s_cfg_mutex || xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    copy_string(dest, max_len, field);
    xSemaphoreGive(s_cfg_mutex);
    return ESP_OK;
}

// Devolve a versão das definições.
uint8_t config_get_version(void) {
    return s_cfg.config_version;
}

// Devolve o identificador do dispositivo.
uint16_t config_get_node_id(void) {
    uint16_t id = DEFAULT_NODE_ID;
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        id = s_cfg.node_id;
        xSemaphoreGive(s_cfg_mutex);
    }
    return id;
}

// Devolve o intervalo entre medições.
uint32_t config_get_sampling_period(void) {
    uint32_t period = DEFAULT_SAMPLING_PERIOD;
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        period = s_cfg.sampling_period_sec;
        xSemaphoreGive(s_cfg_mutex);
    }
    return period;
}

// Devolve o endereço de telemetria.
esp_err_t config_get_telemetry_uri(char *dest, size_t max_len)   { return get_string_field(dest, max_len, s_cfg.telemetry_uri); }

// Devolve o tópico de telemetria.
esp_err_t config_get_telemetry_topic(char *dest, size_t max_len) { return get_string_field(dest, max_len, s_cfg.telemetry_topic); }

// Devolve a base do UUID usado pelo BLE.
esp_err_t config_get_ble_uuid_base(char *dest, size_t max_len)   { return get_string_field(dest, max_len, s_cfg.ble_uuid_base); }

// Devolve o nome da rede Wi-Fi.
esp_err_t config_get_wifi_ssid(char *dest, size_t max_len)       { return get_string_field(dest, max_len, s_cfg.wifi_ssid); }

// Devolve a palavra-passe da rede Wi-Fi.
esp_err_t config_get_wifi_pass(char *dest, size_t max_len)       { return get_string_field(dest, max_len, s_cfg.wifi_pass); }

// Devolve o servidor de hora.
esp_err_t config_get_ntp_server(char *dest, size_t max_len)      { return get_string_field(dest, max_len, s_cfg.ntp_server); }

// Devolve os dados de acesso do CoAP seguro.
esp_err_t config_get_coap_psk(char *identity, size_t identity_len, char *key, size_t key_len) {
    if (!identity || !key || identity_len == 0 || key_len == 0) return ESP_ERR_INVALID_ARG;
    if (!s_cfg_mutex || xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    copy_string(identity, identity_len, s_cfg.coap_psk_identity);
    copy_string(key, key_len, s_cfg.coap_psk_key);
    xSemaphoreGive(s_cfg_mutex);
    return ESP_OK;
}

// Indica se há um nome de rede Wi-Fi definido.
bool config_has_valid_wifi(void) {
    bool valid = false;
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        valid = (strlen(s_cfg.wifi_ssid) > 0);
        xSemaphoreGive(s_cfg_mutex);
    }
    return valid;
}

// Indica se as definições de rede estão completas.
bool config_has_valid_network(void) {
    bool valid = false;
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        valid = strlen(s_cfg.wifi_ssid) > 0 && uri_scheme_ok(s_cfg.telemetry_uri) &&
                check_consistency(&s_cfg) == NULL;
        xSemaphoreGive(s_cfg_mutex);
    }
    return valid;
}

// Devolve as definições da luz do ecrã.
void config_get_backlight(backlight_config_t *out) {
    if (!out) return;
    *out = (backlight_config_t){ DEFAULT_BACKLIGHT_PERIOD_MS, DEFAULT_BACKLIGHT_MIN_DUTY_PCT,
                                 DEFAULT_BACKLIGHT_HYSTERESIS_MV, DEFAULT_POT_FULL_SCALE_MV,
                                 DEFAULT_BACKLIGHT_SCREEN_TIMEOUT_S };
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        *out = s_cfg.backlight;
        xSemaphoreGive(s_cfg_mutex);
    }
}

// Devolve as definições de energia.
void config_get_power(power_config_t *out) {
    if (!out) return;
    if (s_cfg_mutex && xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        *out = s_cfg.power;
        xSemaphoreGive(s_cfg_mutex);
    } else {
        app_config_t d;
        load_defaults(&d);
        *out = d.power;
    }
}

// Cria um JSON com as definições atuais, sem incluir palavras-passe.
char *config_build_echo(void) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;
    if (!s_cfg_mutex || xSemaphoreTake(s_cfg_mutex, pdMS_TO_TICKS(100)) != pdTRUE) {
        cJSON_Delete(root);
        return NULL;
    }
    cJSON_AddNumberToObject(root, "format_version", CONFIG_ECHO_FORMAT_VERSION);
    cJSON_AddNumberToObject(root, "node_id", s_cfg.node_id);
    cJSON_AddNumberToObject(root, "config_version", s_cfg.config_version);
    cJSON_AddNumberToObject(root, "sampling_period", s_cfg.sampling_period_sec);
    cJSON_AddStringToObject(root, "telemetry_uri", s_cfg.telemetry_uri);
    cJSON_AddStringToObject(root, "telemetry_topic", s_cfg.telemetry_topic);
    cJSON_AddStringToObject(root, "wifi_ssid", s_cfg.wifi_ssid);
    cJSON_AddBoolToObject(root, "wifi_pass_set", s_cfg.wifi_pass[0] != '\0');      
    cJSON_AddStringToObject(root, "coap_psk_identity", s_cfg.coap_psk_identity);
    cJSON_AddBoolToObject(root, "coap_psk_set", s_cfg.coap_psk_key[0] != '\0');
    cJSON_AddStringToObject(root, "ntp_server", s_cfg.ntp_server);
    cJSON *bl = cJSON_AddObjectToObject(root, "backlight");
    if (bl) {
        cJSON_AddNumberToObject(bl, "period_ms", s_cfg.backlight.period_ms);
        cJSON_AddNumberToObject(bl, "min_duty_pct", s_cfg.backlight.min_duty_pct);
        cJSON_AddNumberToObject(bl, "hysteresis_mv", s_cfg.backlight.hysteresis_mv);
        cJSON_AddNumberToObject(bl, "pot_full_scale_mv", s_cfg.backlight.pot_full_scale_mv);
        cJSON_AddNumberToObject(bl, "screen_timeout_s", s_cfg.backlight.screen_timeout_s);
    }
    add_power_json(root, &s_cfg.power);
    cJSON_AddBoolToObject(root, "network_trial", s_trial_active);
    if (s_trial_active) {
        int64_t left = (s_trial_deadline_us - esp_timer_get_time()) / 1000000;
        cJSON_AddNumberToObject(root, "trial_left_s", left > 0 ? (double)left : 0);
    }
    cJSON *last = cJSON_AddObjectToObject(root, "last_change");
    if (last) {
        cJSON_AddStringToObject(last, "source", SOURCE_NAMES[s_last_src]);
        cJSON_AddStringToObject(last, "result", s_last_result);
        if (s_last_reason[0]) cJSON_AddStringToObject(last, "reason", s_last_reason);
    }
    xSemaphoreGive(s_cfg_mutex);

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json;
}


// Copia as definições atuais para uma estrutura.
static void current_copy(app_config_t *out) {
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    *out = s_cfg;
    xSemaphoreGive(s_cfg_mutex);
}

// Altera o intervalo entre medições.
esp_err_t config_set_sampling_period(uint32_t period_sec) {
    if (period_sec < 1 || period_sec > 3600) return ESP_ERR_INVALID_ARG;
    app_config_t cand;
    current_copy(&cand);
    cand.sampling_period_sec = period_sec;
    esp_err_t err = commit_candidate(&cand, CONFIG_SRC_BLE, "applied", "");
    memset(&cand, 0, sizeof(cand));
    return err;
}

// Guarda o nome e a palavra-passe da rede Wi-Fi.
esp_err_t config_set_wifi(const char *ssid, const char *pass) {
    return config_set_network(ssid, pass, NULL);
}

// Indica se o endereço de telemetria usa um tipo de ligação aceite.
bool config_uri_is_supported(const char *uri) {
    return uri != NULL && strlen(uri) < sizeof(s_cfg.telemetry_uri) && uri_scheme_ok(uri);
}

// Guarda as definições da rede e, se indicado, o endereço de telemetria.
esp_err_t config_set_network(const char *ssid, const char *pass, const char *uri) {
    if (!ssid || !pass) return ESP_ERR_INVALID_ARG;
    size_t ssid_len = strlen(ssid);
    size_t pass_len = strlen(pass);
    if (ssid_len == 0 || ssid_len >= sizeof(s_cfg.wifi_ssid)) return ESP_ERR_INVALID_ARG;
    if (pass_len != 0 && (pass_len < 8 || pass_len > 63)) return ESP_ERR_INVALID_ARG;
    if (uri != NULL && !config_uri_is_supported(uri)) return ESP_ERR_INVALID_ARG;

    app_config_t cand;
    current_copy(&cand);
    copy_string(cand.wifi_ssid, sizeof(cand.wifi_ssid), ssid);
    copy_string(cand.wifi_pass, sizeof(cand.wifi_pass), pass);
    if (uri != NULL) copy_string(cand.telemetry_uri, sizeof(cand.telemetry_uri), uri);

    esp_err_t err = (check_consistency(&cand) != NULL) ? ESP_ERR_INVALID_ARG
                    : commit_candidate(&cand, CONFIG_SRC_BLE, "applied", "");
    memset(&cand, 0, sizeof(cand));
    return err;
}

// Coloca um JSON na fila para ser validado e aplicado.
esp_err_t config_submit_json(const char *json, size_t len, config_source_t src) {
    if (json == NULL || len == 0 || len > SUBMIT_MAX_LEN || s_cmd_queue == NULL) return ESP_ERR_INVALID_ARG;
    config_cmd_t cmd = { .type = CMD_SUBMIT, .src = src, .json = malloc(len + 1) };
    if (cmd.json == NULL) return ESP_ERR_NO_MEM;
    memcpy(cmd.json, json, len);
    cmd.json[len] = '\0';
    if (xQueueSend(s_cmd_queue, &cmd, 0) != pdTRUE) {
        memset(cmd.json, 0, len);
        free(cmd.json);
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

// Avisa a tarefa de configuração de que a ligação foi confirmada.
void config_network_confirmed(void) {
    if (s_cmd_queue == NULL) return;
    config_cmd_t cmd = { .type = CMD_CONFIRM };
    xQueueSend(s_cmd_queue, &cmd, 0);
}

// Avisa a tarefa de configuração de que o cartão SD está disponível.
void config_sd_available(SemaphoreHandle_t spi_mutex) {
    if (s_spi_mutex != NULL || !s_cmd_queue || !spi_mutex) return;
    s_reload_spi = spi_mutex;
    config_cmd_t cmd = { .type = CMD_RELOAD };
    xQueueSend(s_cmd_queue, &cmd, 0);
}
