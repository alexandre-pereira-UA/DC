#pragma once
#include <stdint.h>
#include "esp_err.h"

/** @brief Loads the next sequence number from NVS and reserves a block. */
esp_err_t seq_counter_init(uint32_t *first_seq);

/** @brief Next monotonic sequence number (an NVS write only once per block). */
uint32_t seq_counter_next(void);