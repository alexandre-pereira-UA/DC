#include "ble_config.h"
#include "config.h"
#include "system_status.h"
#include "host/ble_hs.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "power_source.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>

static const char *TAG = "BLE_CFG";


#define BLE_CONFIG_FORMAT_VERSION   1

#define SSID_MAX_LEN        32
#define PASS_MAX_LEN        64
#define URI_MAX_LEN         127
#define CMD_QUEUE_LEN       4
#define CMD_APPLY_NETWORK   0x01   
#define POWER_JSON_MAX      200   


enum {
    CHR_PERIOD  = 1,   
    CHR_SSID    = 2,   
    CHR_PASS    = 3,   
    CHR_URI     = 4,   
    CHR_COMMAND = 5,   
    CHR_STATUS  = 6,   
    CHR_POWER   = 7,
    CHR_COUNT   = 7,
};

enum {
    PROV_STATE_CONNECTED  = 0,  
    PROV_STATE_WAITING    = 1,  
    PROV_STATE_CONNECTING = 2,   
    PROV_STATE_FAILED     = 3,  
    PROV_STATE_OFFLINE    = 4,   
};

enum { APPLY_NONE = 0, APPLY_OK = 1, APPLY_INVALID = 2, APPLY_STORAGE_ERROR = 3 };

typedef enum { CMD_SET_PERIOD, CMD_APPLY } ble_config_cmd_type_t;
typedef struct {
    ble_config_cmd_type_t type;
    uint16_t value;
} ble_config_cmd_t;

static bool s_service_ok = false;
static ble_uuid128_t s_svc_uuid;
static ble_uuid128_t s_chr_uuid[CHR_COUNT + 1];          
static uint16_t s_status_handle = 0;
static QueueHandle_t s_cmd_queue = NULL;

static SemaphoreHandle_t s_stage_mutex = NULL;
static char s_staged_ssid[SSID_MAX_LEN + 1];
static char s_staged_pass[PASS_MAX_LEN + 1];
static char s_staged_uri[URI_MAX_LEN + 1];
static bool s_has_ssid, s_has_pass, s_has_uri;
static volatile uint8_t s_last_apply = APPLY_NONE;


// Lê um UUID em texto e guarda os seus bytes na ordem usada por BLE.
static bool parse_uuid_le(const char *text, uint8_t out_le[16]) {
    uint8_t be[16];
    int nibbles = 0;
    for (const char *p = text; *p && nibbles < 32; p++) {
        if (*p == '-') continue;
        if (!isxdigit((unsigned char)*p)) return false;
        int v = isdigit((unsigned char)*p) ? *p - '0' : toupper((unsigned char)*p) - 'A' + 10;
        if (nibbles % 2 == 0) be[nibbles / 2] = (uint8_t)(v << 4);
        else                  be[nibbles / 2] |= (uint8_t)v;
        nibbles++;
    }
    if (nibbles != 32) return false;
    for (int i = 0; i < 16; i++) out_le[i] = be[15 - i];
    return true;
}

// Cria um UUID de serviço ou de característica a partir da base.
static void make_uuid(ble_uuid128_t *uuid, const uint8_t base_le[16], uint8_t index) {
    uuid->u.type = BLE_UUID_TYPE_128;
    memcpy(uuid->value, base_le, 16);
    uuid->value[12] = index;           
}


// Indica o estado atual da ligação Wi-Fi.
static uint8_t provisioning_state(void) {
    uint32_t bits = system_status_get();
    if ((bits & SYS_STATUS_WIFI_UP) && !(bits & SYS_STATUS_PROVISIONING)) return PROV_STATE_CONNECTED;
    if (bits & SYS_STATUS_WIFI_CONNECTING)                                  return PROV_STATE_CONNECTING;
    if ((bits & SYS_STATUS_PROVISIONING) && (bits & SYS_STATUS_WIFI_AUTH_FAIL)) return PROV_STATE_FAILED;
    if (bits & SYS_STATUS_PROVISIONING)                                     return PROV_STATE_WAITING;
    return PROV_STATE_OFFLINE;
}

// Junta a versão do formato ao texto antes de o devolver por BLE.
static int append_versioned_text(struct os_mbuf *om, const char *text) {
    uint8_t ver = BLE_CONFIG_FORMAT_VERSION;
    if (os_mbuf_append(om, &ver, 1) != 0) return BLE_ATT_ERR_INSUFFICIENT_RES;
    return os_mbuf_append(om, text, strlen(text)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

// Lê um valor enviado por BLE e verifica o seu formato e tamanho.
static int read_write_value(struct ble_gatt_access_ctxt *ctxt, uint8_t *buf, uint16_t buf_size,
                            uint16_t max_value, const uint8_t **val, uint16_t *val_len, bool *is_text) {
    uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (len == 0 || len > buf_size - 1) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (ble_hs_mbuf_to_flat(ctxt->om, buf, buf_size - 1, &len) != 0) return BLE_ATT_ERR_UNLIKELY;
    buf[len] = '\0';

    if (buf[0] == BLE_CONFIG_FORMAT_VERSION) {
        *val = buf + 1;
        *val_len = len - 1;
        *is_text = false;
    } else if (len >= 2 && buf[0] == '0' + BLE_CONFIG_FORMAT_VERSION && buf[1] == ':') {
        *val = buf + 2;
        *val_len = len - 2;
        *is_text = true;
    } else {
        return BLE_ATT_ERR_VALUE_NOT_ALLOWED;         
    }
    return (*val_len <= max_value) ? 0 : BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
}

// Guarda temporariamente um texto recebido por BLE.
static int stage_text(char *dest, size_t dest_size, bool *flag, const uint8_t *val, uint16_t val_len) {
    if (val_len >= dest_size) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    xSemaphoreTake(s_stage_mutex, portMAX_DELAY);
    memcpy(dest, val, val_len);
    dest[val_len] = '\0';
    *flag = true;
    xSemaphoreGive(s_stage_mutex);
    return 0;
}

// Converte o tempo de medição recebido em texto para um número.
static bool parse_period_text(const uint8_t *val, uint16_t len, uint16_t *out) {
    if (len == 0 || len > 4) return false;
    uint32_t v = 0;
    for (uint16_t i = 0; i < len; i++) {
        if (!isdigit(val[i])) return false;
        v = v * 10 + (val[i] - '0');
    }
    *out = (uint16_t)v;
    return true;
}

// Trata pedidos de leitura e escrita das definições BLE.
static int config_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                            struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn_handle; (void)attr_handle;
    int chr = (int)(intptr_t)arg;
    uint8_t buf[2 + URI_MAX_LEN + 1];
    const uint8_t *val = NULL;
    uint16_t val_len = 0;
    bool is_text = false;
    int rc;

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        switch (chr) {
            case CHR_PERIOD: {
                uint32_t period = config_get_sampling_period();
                uint8_t value[3] = { BLE_CONFIG_FORMAT_VERSION, (uint8_t)(period & 0xFF), (uint8_t)(period >> 8) };
                return os_mbuf_append(ctxt->om, value, sizeof(value)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
            }
            case CHR_SSID: {
                char ssid[SSID_MAX_LEN + 1] = {0};
                config_get_wifi_ssid(ssid, sizeof(ssid));
                return append_versioned_text(ctxt->om, ssid);
            }
            case CHR_URI: {
                char uri[URI_MAX_LEN + 1] = {0};
                config_get_telemetry_uri(uri, sizeof(uri));
                return append_versioned_text(ctxt->om, uri);
            }
            case CHR_STATUS: {
                uint8_t value[3] = { BLE_CONFIG_FORMAT_VERSION, provisioning_state(), s_last_apply };
                return os_mbuf_append(ctxt->om, value, sizeof(value)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
            }
            case CHR_POWER: {
            power_config_t p;
            config_get_power(&p);
            int b = (int)(p.base_ma * 10 + 0.5f), w = (int)(p.wifi_ma * 10 + 0.5f), l = (int)(p.ble_ma * 10 + 0.5f);
            char text[POWER_JSON_MAX];
            snprintf(text, sizeof(text),
                    "{\"source\":\"%s\",\"capacity_mah\":%u,\"start_pct\":%u,\"time_scale\":%u,"
                    "\"base_ma\":%d.%d,\"wifi_ma\":%d.%d,\"ble_ma\":%d.%d}",
                    p.simulated ? "simulated" : "usb", p.capacity_mah, p.start_pct, p.time_scale,
                    b / 10, b % 10, w / 10, w % 10, l / 10, l % 10);
            return append_versioned_text(ctxt->om, text);
            }
            default:
                return BLE_ATT_ERR_READ_NOT_PERMITTED;   
        }
    }

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    ESP_LOGI(TAG, "Write on characteristic %d (%u bytes)", chr, (unsigned)OS_MBUF_PKTLEN(ctxt->om));

    switch (chr) {
        case CHR_PERIOD: {
            rc = read_write_value(ctxt, buf, sizeof(buf), 4, &val, &val_len, &is_text);
            if (rc != 0) return rc;
            uint16_t period = 0;
            if (is_text) {
                if (!parse_period_text(val, val_len, &period)) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
            } else {
                if (val_len != 2) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
                period = (uint16_t)(val[0] | (val[1] << 8));      
            }
            if (period < 1 || period > 3600) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
            ble_config_cmd_t cmd = { .type = CMD_SET_PERIOD, .value = period };
            return xQueueSend(s_cmd_queue, &cmd, 0) == pdTRUE ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        case CHR_SSID:
            rc = read_write_value(ctxt, buf, sizeof(buf), SSID_MAX_LEN, &val, &val_len, &is_text);
            if (rc != 0) return rc;
            if (val_len == 0) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
            ESP_LOGI(TAG, "SSID staged (%u characters): waiting for apply", (unsigned)val_len);
            return stage_text(s_staged_ssid, sizeof(s_staged_ssid), &s_has_ssid, val, val_len);
        case CHR_PASS:
            rc = read_write_value(ctxt, buf, sizeof(buf), PASS_MAX_LEN, &val, &val_len, &is_text);
            if (rc == 0 && val_len != 0 && (val_len < 8 || val_len > 63)) rc = BLE_ATT_ERR_VALUE_NOT_ALLOWED;
            if (rc == 0) {
                ESP_LOGI(TAG, "Password staged (%u characters)", (unsigned)val_len);  
                rc = stage_text(s_staged_pass, sizeof(s_staged_pass), &s_has_pass, val, val_len);
            }
            memset(buf, 0, sizeof(buf));
            return rc;
        case CHR_URI:
            rc = read_write_value(ctxt, buf, sizeof(buf), URI_MAX_LEN, &val, &val_len, &is_text);
            if (rc != 0) return rc;
            if (!config_uri_is_supported((const char *)val)) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
            ESP_LOGI(TAG, "URI staged: waiting for apply");
            return stage_text(s_staged_uri, sizeof(s_staged_uri), &s_has_uri, val, val_len);
        case CHR_COMMAND: {
            rc = read_write_value(ctxt, buf, sizeof(buf), 8, &val, &val_len, &is_text);
            if (rc != 0) return rc;
            bool apply = is_text ? ((val_len == 1 && val[0] == '1') ||
                                    (val_len == 5 && strncmp((const char *)val, "apply", 5) == 0))
                                 : (val_len == 1 && val[0] == CMD_APPLY_NETWORK);
            if (!apply) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
            if (!s_has_ssid && !s_has_pass && !s_has_uri) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;  
            ble_config_cmd_t cmd = { .type = CMD_APPLY };
            return xQueueSend(s_cmd_queue, &cmd, 0) == pdTRUE ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        case CHR_POWER: {
            uint8_t pbuf[POWER_JSON_MAX + 3];
            rc = read_write_value(ctxt, pbuf, sizeof(pbuf), POWER_JSON_MAX, &val, &val_len, &is_text);
            if (rc != 0) return rc;
            char json[POWER_JSON_MAX + 32];
            int n;
            if (val_len == 3 && strncmp((const char *)val, "usb", 3) == 0) {
                n = snprintf(json, sizeof(json), "{\"power\":{\"source\":\"usb\"}}");
            } else if (val_len == 9 && strncmp((const char *)val, "simulated", 9) == 0) {
                n = snprintf(json, sizeof(json), "{\"power\":{\"source\":\"simulated\"}}");
            } else if (val_len > 0 && val[0] == '{') {
                n = snprintf(json, sizeof(json), "{\"power\":%.*s}", (int)val_len, (const char *)val);
            } else {
                return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
            }
            if (n <= 0 || n >= (int)sizeof(json)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            ESP_LOGI(TAG, "Power config via BLE: %s", json);
            return config_submit_json(json, (size_t)n, CONFIG_SRC_BLE) == ESP_OK ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        default:
            return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    }
}


#define CFG_RW   (BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN | \
                  BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN)



#define CFG_WO   (BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN)
#define CFG_RN   (BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_NOTIFY)

// Devolve o nome da característica quando é pedido por BLE.
static int name_dsc_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn_handle; (void)attr_handle;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_DSC) return BLE_ATT_ERR_UNLIKELY;
    const char *name = (const char *)arg;
    return os_mbuf_append(ctxt->om, name, strlen(name)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

#define USER_DESCRIPTION(name) (struct ble_gatt_dsc_def[]) { \
    { .uuid = BLE_UUID16_DECLARE(0x2901), .att_flags = BLE_ATT_F_READ, \
      .access_cb = name_dsc_access_cb, .arg = (void *)(name) }, { 0 } }

static const struct ble_gatt_svc_def s_config_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            { .uuid = &s_chr_uuid[CHR_PERIOD].u,  .access_cb = config_access_cb, .arg = (void *)(intptr_t)CHR_PERIOD,  .flags = CFG_RW,
              .descriptors = USER_DESCRIPTION("Sampling period (s)") },
            { .uuid = &s_chr_uuid[CHR_SSID].u,    .access_cb = config_access_cb, .arg = (void *)(intptr_t)CHR_SSID,    .flags = CFG_RW,
              .descriptors = USER_DESCRIPTION("Wi-Fi SSID") },
            { .uuid = &s_chr_uuid[CHR_PASS].u,    .access_cb = config_access_cb, .arg = (void *)(intptr_t)CHR_PASS,    .flags = CFG_WO,
              .descriptors = USER_DESCRIPTION("Wi-Fi password (write only)") },
            { .uuid = &s_chr_uuid[CHR_URI].u,     .access_cb = config_access_cb, .arg = (void *)(intptr_t)CHR_URI,     .flags = CFG_RW,
              .descriptors = USER_DESCRIPTION("Telemetry URI") },
            { .uuid = &s_chr_uuid[CHR_COMMAND].u, .access_cb = config_access_cb, .arg = (void *)(intptr_t)CHR_COMMAND, .flags = CFG_WO,
              .descriptors = USER_DESCRIPTION("Command: 01=apply, 02=retry") },
            { .uuid = &s_chr_uuid[CHR_STATUS].u,  .access_cb = config_access_cb, .arg = (void *)(intptr_t)CHR_STATUS,  .flags = CFG_RN,
              .val_handle = &s_status_handle,
              .descriptors = USER_DESCRIPTION("Provisioning status") },
            { .uuid = &s_chr_uuid[CHR_POWER].u,   .access_cb = config_access_cb, .arg = (void *)(intptr_t)CHR_POWER,   .flags = CFG_RW,
              .descriptors = USER_DESCRIPTION("Power: 1:usb | 1:simulated") },
            { 0 }
        },
    },
    { 0 }
};


// Cria e regista o serviço BLE para ler e alterar definições.
esp_err_t ble_config_init(void) {
    char base_text[40] = {0};
    uint8_t base_le[16];
    if (config_get_ble_uuid_base(base_text, sizeof(base_text)) != ESP_OK || !parse_uuid_le(base_text, base_le)) {
        ESP_LOGE(TAG, "Invalid ble_uuid_base in config: configuration service disabled");
        return ESP_ERR_INVALID_ARG;
    }
    make_uuid(&s_svc_uuid, base_le, 0x00);
    for (uint8_t i = 1; i <= CHR_COUNT; i++) make_uuid(&s_chr_uuid[i], base_le, i);

    s_stage_mutex = xSemaphoreCreateMutex();
    s_cmd_queue = xQueueCreate(CMD_QUEUE_LEN, sizeof(ble_config_cmd_t));
    if (!s_stage_mutex || !s_cmd_queue) return ESP_ERR_NO_MEM;

    int rc = ble_gatts_count_cfg(s_config_svcs);
    if (rc == 0) rc = ble_gatts_add_svcs(s_config_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "GATT registration failed: rc=%d", rc);
        return ESP_FAIL;
    }
    s_service_ok = true;
    ESP_LOGI(TAG, "Configuration service %s registered", base_text);
    return ESP_OK;
}

// Devolve a fila de comandos recebidos por BLE.
QueueHandle_t ble_config_get_cmd_queue(void) {
    return s_cmd_queue;
}

// Devolve o UUID do serviço de configuração, se estiver ativo.
const ble_uuid128_t *ble_config_get_service_uuid(void) {
    return s_service_ok ? &s_svc_uuid : NULL;
}

// Avisa os clientes BLE de que o estado mudou.
void ble_config_notify_status(void) {
    if (s_status_handle != 0) {
        ble_gatts_chr_updated(s_status_handle);   
    }
}

// Lê e aplica o próximo comando recebido por BLE.
void ble_config_process_next_cmd(void) {
    ble_config_cmd_t cmd;
    if (xQueueReceive(s_cmd_queue, &cmd, 0) != pdTRUE) return;

    if (cmd.type == CMD_SET_PERIOD) {
        esp_err_t err = config_set_sampling_period(cmd.value);   
        ESP_LOGI(TAG, "Period %u s via BLE: %s", cmd.value, esp_err_to_name(err));
        return;
    }

    char ssid[SSID_MAX_LEN + 1], pass[PASS_MAX_LEN + 1], uri[URI_MAX_LEN + 1];
    bool has_ssid, has_pass, has_uri;
    xSemaphoreTake(s_stage_mutex, portMAX_DELAY);
    memcpy(ssid, s_staged_ssid, sizeof(ssid));
    memcpy(pass, s_staged_pass, sizeof(pass));
    memcpy(uri, s_staged_uri, sizeof(uri));
    has_ssid = s_has_ssid;
    has_pass = s_has_pass;
    has_uri = s_has_uri;
    xSemaphoreGive(s_stage_mutex);

    if (!has_ssid) {
        config_get_wifi_ssid(ssid, sizeof(ssid));
        if (!has_pass) config_get_wifi_pass(pass, sizeof(pass));
    } else if (!has_pass) {
        pass[0] = '\0';
    }

    esp_err_t err = config_set_network(ssid, pass, has_uri ? uri : NULL);
    memset(pass, 0, sizeof(pass));                    

    if (err == ESP_OK) {
        s_last_apply = APPLY_OK;
        xSemaphoreTake(s_stage_mutex, portMAX_DELAY);
        memset(s_staged_pass, 0, sizeof(s_staged_pass));
        s_has_ssid = s_has_pass = s_has_uri = false;
        xSemaphoreGive(s_stage_mutex);
    } else {
        s_last_apply = (err == ESP_ERR_INVALID_ARG) ? APPLY_INVALID : APPLY_STORAGE_ERROR;
    }
    ESP_LOGI(TAG, "Apply network config: %s", esp_err_to_name(err));
    ble_config_notify_status();
}