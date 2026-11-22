#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/** @brief Registos para IP_EVENT_STA_GOT_IP; o SNTP inicia no primeiro endereço IP. */
esp_err_t timesync_init(void);

/** @brief Hora UTC atual em ms. Devolve «false» até à primeira sincronização. */
bool timesync_get_utc_ms(int64_t *utc_ms);