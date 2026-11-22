#pragma once
#include <stdint.h>
#include <stdbool.h>

void ble_ess_init(void);
void ble_ess_update_values(bool valid, float temp, float hum);
uint16_t ble_ess_get_temp_handle(void);
uint16_t ble_ess_get_hum_handle(void);