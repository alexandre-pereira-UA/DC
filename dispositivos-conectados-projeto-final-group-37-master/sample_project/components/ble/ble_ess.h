#pragma once
#include <stdint.h>
#include <stdbool.h>

void ble_ess_init(void);
void ble_ess_update_values(bool valid, float temp, float hum);
void ble_ess_send_notifications(uint16_t conn_handle);
uint16_t ble_ess_get_temp_handle(void);
uint16_t ble_ess_get_hum_handle(void);