#ifndef CONFIG_MANAGER_H
#define CONFIG_MANAGER_H

#include "esp_err.h"
#include <stdint.h>

typedef struct {
    uint32_t config_version;
    uint16_t node_id;
    uint32_t sampling_period_s;
    uint32_t telemetry_period_s;
    uint8_t display_enabled;
    char mqtt_uri[128];
    char mqtt_topic[96];
    char wifi_ssid[33];
    char wifi_password[65];
} econode_config_t;

#define ECONODE_CONFIG_VERSION 1
#define ECONODE_NODE_ID 1036

esp_err_t config_manager_load(econode_config_t *config);
esp_err_t config_manager_save(const econode_config_t *config);
void config_manager_defaults(econode_config_t *config);

#endif
