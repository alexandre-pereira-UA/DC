#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_event.h"

#define ECONODE_CONFIG_FILE_PATH "/sdcard/config.json"

esp_err_t config_init(SemaphoreHandle_t spi_mutex);

ESP_EVENT_DECLARE_BASE(CONFIG_EVENT);
enum { CONFIG_EVENT_CHANGED };

typedef struct {
    uint16_t period_ms;          
    uint8_t  min_duty_pct;       
    uint16_t hysteresis_mv;      
    uint16_t pot_full_scale_mv;  
} backlight_config_t;

void config_get_backlight(backlight_config_t *out);

uint8_t   config_get_version(void);
uint16_t  config_get_node_id(void);
uint32_t  config_get_sampling_period(void);
esp_err_t config_get_telemetry_uri(char *dest, size_t max_len);
esp_err_t config_get_telemetry_topic(char *dest, size_t max_len);
esp_err_t config_get_ble_uuid_base(char *dest, size_t max_len);
esp_err_t config_get_wifi_ssid(char *dest, size_t max_len);
esp_err_t config_get_wifi_pass(char *dest, size_t max_len);
esp_err_t config_get_ntp_server(char *dest, size_t max_len);
bool      config_has_valid_wifi(void);

esp_err_t config_set_sampling_period(uint32_t period_sec);
esp_err_t config_set_wifi(const char *ssid, const char *pass);
esp_err_t config_save_to_sd(void);

/** @brief true if the telemetry client accepts this URI (mqtt:// or ws://, fits in the config). */
bool      config_uri_is_supported(const char *uri);

/**
 * @brief Sets the network in one atomic save + one CONFIG_CHANGED (RF9/RF10).
 * @param ssid  1..32 characters
 * @param pass  "" for an open network, otherwise 8..63 characters (WPA2)
 * @param uri   new telemetry URI, or NULL to keep the current one
 * @return ESP_ERR_INVALID_ARG if a value is invalid (nothing is changed)
 */
esp_err_t config_set_network(const char *ssid, const char *pass, const char *uri);