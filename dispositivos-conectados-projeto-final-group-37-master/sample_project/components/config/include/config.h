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

/** @brief verdadeiro se o cliente de telemetria aceitar este URI (mqtt:// ou ws://, cabe na configuração). */
bool      config_uri_is_supported(const char *uri);

/**
 * @brief Configura a rede com uma única gravação atómica + um CONFIG_CHANGED (RF9/RF10).
 * @param ssid  1..32 caracteres
 * @param pass  "" para uma rede aberta; caso contrário, 8..63 caracteres (WPA2)
 * @param uri   novo URI de telemetria, ou NULL para manter o atual
 * @return ESP_ERR_INVALID_ARG se um valor for inválido (nada é alterado)
 */
esp_err_t config_set_network(const char *ssid, const char *pass, const char *uri);