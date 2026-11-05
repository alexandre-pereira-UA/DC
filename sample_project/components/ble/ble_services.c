#include "ble_services.h"
#include "config_manager.h"
#include "esp_log.h"
#include "host/ble_hs.h"
#include "host/ble_gatt.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "BLE";

#define ESS_SERVICE_UUID 0x181A
#define TEMPERATURE_UUID 0x2A6E
#define HUMIDITY_UUID 0x2A6F
#define CONFIG_PERIOD_UUID 1
#define CONFIG_SSID_UUID 2
#define CONFIG_PASSWORD_UUID 3
#define CONFIG_URI_UUID 4

static const ble_uuid128_t s_config_service_uuid =
    BLE_UUID128_DECLARE(0xE0, 0xC0, 0xDE, 0x00, 0x00, 0x00, 0x40, 0x00,
                        0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x0C);
static const ble_uuid128_t s_config_period_uuid =
    BLE_UUID128_DECLARE(0xE0, 0xC0, 0xDE, 0x01, 0x00, 0x00, 0x40, 0x00,
                        0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x0C);
static const ble_uuid128_t s_config_ssid_uuid =
    BLE_UUID128_DECLARE(0xE0, 0xC0, 0xDE, 0x02, 0x00, 0x00, 0x40, 0x00,
                        0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x0C);
static const ble_uuid128_t s_config_password_uuid =
    BLE_UUID128_DECLARE(0xE0, 0xC0, 0xDE, 0x03, 0x00, 0x00, 0x40, 0x00,
                        0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x0C);
static const ble_uuid128_t s_config_uri_uuid =
    BLE_UUID128_DECLARE(0xE0, 0xC0, 0xDE, 0x04, 0x00, 0x00, 0x40, 0x00,
                        0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x0C);

static bool s_ready;
static bool s_provisioning;
static uint16_t s_temperature_handle;
static uint16_t s_humidity_handle;
static int16_t s_temperature;
static uint16_t s_humidity;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static econode_config_t s_config;

static int read_value(struct ble_gatt_access_ctxt *ctxt, const void *value, size_t length)
{
    return os_mbuf_append(ctxt->om, value, length) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int config_access(uint16_t conn_handle, uint16_t attr_handle,
                         struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    uintptr_t uuid = (uintptr_t)ctxt->chr->arg;
    uint8_t buffer[96];
    uint16_t length = 0;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        if (uuid == CONFIG_PERIOD_UUID) {
            uint32_t period = s_config.sampling_period_s;
            return read_value(ctxt, &period, sizeof(period));
        }
        if (uuid == CONFIG_URI_UUID) {
            return read_value(ctxt, s_config.mqtt_uri, strlen(s_config.mqtt_uri));
        }
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    if (ble_hs_mbuf_to_flat(ctxt->om, buffer, sizeof(buffer) - 1, &length) != 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    buffer[length] = '\0';
    if (uuid == CONFIG_PERIOD_UUID) {
        char *end = NULL;
        unsigned long period = strtoul((char *)buffer, &end, 10);
        if (end == (char *)buffer || *end != '\0' || period < 1 || period > 3600) {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        s_config.sampling_period_s = (uint32_t)period;
    } else if (uuid == CONFIG_SSID_UUID) {
        strlcpy(s_config.wifi_ssid, (char *)buffer, sizeof(s_config.wifi_ssid));
    } else if (uuid == CONFIG_PASSWORD_UUID) {
        strlcpy(s_config.wifi_password, (char *)buffer, sizeof(s_config.wifi_password));
    } else if (uuid == CONFIG_URI_UUID) {
        strlcpy(s_config.mqtt_uri, (char *)buffer, sizeof(s_config.mqtt_uri));
    } else {
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    }
    s_provisioning = true;
    return config_manager_save(&s_config) == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
}

static int sensor_access(uint16_t conn_handle, uint16_t attr_handle,
                         struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    uint16_t uuid = ble_uuid_u16(ctxt->chr->uuid);
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_READ_NOT_PERMITTED;
    if (uuid == TEMPERATURE_UUID) return read_value(ctxt, &s_temperature, sizeof(s_temperature));
    if (uuid == HUMIDITY_UUID) return read_value(ctxt, &s_humidity, sizeof(s_humidity));
    return BLE_ATT_ERR_UNLIKELY;
}

static const struct ble_gatt_svc_def s_services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(ESS_SERVICE_UUID),
        .characteristics = (struct ble_gatt_chr_def[]) {
            { .uuid = BLE_UUID16_DECLARE(TEMPERATURE_UUID), .access_cb = sensor_access,
              .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY, .val_handle = &s_temperature_handle },
            { .uuid = BLE_UUID16_DECLARE(HUMIDITY_UUID), .access_cb = sensor_access,
              .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY, .val_handle = &s_humidity_handle },
            { 0 }
        }
    },
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_config_service_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            { .uuid = &s_config_period_uuid.u, .arg = (void *)(uintptr_t)CONFIG_PERIOD_UUID, .access_cb = config_access,
              .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE },
            { .uuid = &s_config_ssid_uuid.u, .arg = (void *)(uintptr_t)CONFIG_SSID_UUID, .access_cb = config_access,
              .flags = BLE_GATT_CHR_F_WRITE },
            { .uuid = &s_config_password_uuid.u, .arg = (void *)(uintptr_t)CONFIG_PASSWORD_UUID, .access_cb = config_access,
              .flags = BLE_GATT_CHR_F_WRITE },
            { .uuid = &s_config_uri_uuid.u, .arg = (void *)(uintptr_t)CONFIG_URI_UUID, .access_cb = config_access,
              .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE },
            { 0 }
        }
    },
    { 0 }
};

static int gap_event(struct ble_gap_event *event, void *arg)
{
    if (event->type == BLE_GAP_EVENT_CONNECT && event->connect.status == 0) {
        s_conn_handle = event->connect.conn_handle;
    } else if (event->type == BLE_GAP_EVENT_DISCONNECT) {
        s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    }
    return 0;
}

static void on_sync(void)
{
    struct ble_gap_adv_params params = {0};
    ble_svc_gap_device_name_set("EcoNode");
    ble_gap_adv_set_fields(&(struct ble_hs_adv_fields) {
        .name = (uint8_t *)"EcoNode", .name_len = 7, .name_is_complete = 1
    });
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
}

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_services_start(void)
{
    config_manager_defaults(&s_config);
    (void)config_manager_load(&s_config);
    nimble_port_init();
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_gatts_count_cfg(s_services);
    ble_gatts_add_svcs(s_services);
    ble_hs_cfg.sync_cb = on_sync;
    nimble_port_freertos_init(host_task);
    s_ready = true;
    s_provisioning = s_config.wifi_ssid[0] == '\0';
    ESP_LOGI(TAG, "BLE ESS and protected configuration service started");
    return ESP_OK;
}

esp_err_t ble_services_update(const sensor_sample_t *sample)
{
    if (!s_ready || sample == NULL || sample->format_version != SENSOR_DATA_FORMAT_VERSION) {
        return ESP_ERR_INVALID_STATE;
    }
    s_temperature = (int16_t)(sample->temperature * 100.0f);
    s_humidity = (uint16_t)(sample->humidity * 100.0f);
    if (s_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
        ble_gatts_notify(s_conn_handle, s_temperature_handle);
        ble_gatts_notify(s_conn_handle, s_humidity_handle);
    }
    return ESP_OK;
}

bool ble_services_is_provisioning(void)
{
    return s_provisioning;
}
