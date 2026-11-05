#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define ECONODE_CONFIG_FILE_PATH "/sdcard/config.json"

esp_err_t config_init(SemaphoreHandle_t spi_mutex);

// Getters Thread-Safe
uint8_t   config_get_version(void);
uint16_t  config_get_node_id(void);
uint32_t  config_get_sampling_period(void);
esp_err_t config_get_telemetry_uri(char *dest, size_t max_len);
esp_err_t config_get_telemetry_topic(char *dest, size_t max_len);
esp_err_t config_get_ble_uuid_base(char *dest, size_t max_len);
esp_err_t config_get_wifi_ssid(char *dest, size_t max_len);
esp_err_t config_get_wifi_pass(char *dest, size_t max_len);
bool      config_has_valid_wifi(void);

// Setters
esp_err_t config_set_sampling_period(uint32_t period_sec);
esp_err_t config_set_wifi(const char *ssid, const char *pass);
esp_err_t config_save_to_sd(void);