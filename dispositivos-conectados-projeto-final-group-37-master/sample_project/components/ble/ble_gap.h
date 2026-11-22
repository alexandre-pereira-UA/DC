#pragma once
/* Private header of the ble component (not in include/): GAP functions used by ble_task.c.
 * Replaces the extern declarations that were in ble_task.c (RNF7). */
#include <stdbool.h>
#include <stdint.h>

void     ble_gap_init_stack(void);
uint16_t ble_gap_get_conn_handle(void);
bool     ble_gap_is_temp_subscribed(void);
bool     ble_gap_is_hum_subscribed(void);