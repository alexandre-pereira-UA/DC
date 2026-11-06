#pragma once
#include <stdint.h>
#include "esp_err.h"

/* System state bits. Modules SET their own state here; the LED and the display
 * only READ it, so they never depend on the modules that produce it (RNF7). */
#define SYS_STATUS_WIFI_UP        (1u << 0)
#define SYS_STATUS_SERVER_UP      (1u << 1)
#define SYS_STATUS_BLE_ADV        (1u << 2)
#define SYS_STATUS_BLE_CONN       (1u << 3)
#define SYS_STATUS_PROVISIONING   (1u << 4)
#define SYS_STATUS_TX_ACTIVE      (1u << 5)
#define SYS_STATUS_SENSOR_ERROR   (1u << 6)
#define SYS_STATUS_SD_ERROR       (1u << 7)
#define SYS_STATUS_SD_FULL        (1u << 8)
#define SYS_STATUS_CONFIG_ERROR   (1u << 9)
#define SYS_STATUS_ANY_ERROR (SYS_STATUS_SENSOR_ERROR | SYS_STATUS_SD_ERROR | \
                                 SYS_STATUS_SD_FULL | SYS_STATUS_CONFIG_ERROR)

esp_err_t system_status_init(void);
void      system_status_set(uint32_t bits);
void      system_status_clear(uint32_t bits);
uint32_t  system_status_get(void);
