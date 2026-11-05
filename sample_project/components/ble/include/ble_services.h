#ifndef BLE_SERVICES_H
#define BLE_SERVICES_H
#include "esp_err.h"
#include "sensor_data.h"
#include <stdbool.h>
esp_err_t ble_services_start(void);
esp_err_t ble_services_update(const sensor_sample_t *sample);
bool ble_services_is_provisioning(void);
#endif
