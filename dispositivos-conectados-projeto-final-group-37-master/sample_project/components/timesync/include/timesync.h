#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/** @brief Registers for IP_EVENT_STA_GOT_IP; SNTP starts on the first IP address. */
esp_err_t timesync_init(void);

/** @brief Current UTC time in ms. Returns false until the first synchronisation. */
bool timesync_get_utc_ms(int64_t *utc_ms);