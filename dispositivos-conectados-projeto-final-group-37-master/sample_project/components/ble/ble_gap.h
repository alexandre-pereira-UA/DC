#pragma once

#include <stdbool.h>
#include <stdint.h>

void     ble_gap_init_stack(void);
uint16_t ble_gap_get_conn_handle(void);
bool     ble_gap_is_temp_subscribed(void);
bool     ble_gap_is_hum_subscribed(void);