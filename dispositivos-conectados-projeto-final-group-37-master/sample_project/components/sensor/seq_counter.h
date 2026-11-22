#pragma once
#include <stdint.h>
#include "esp_err.h"

/** @brief Carrega o próximo número de sequência do NVS e reserva um bloco. */
esp_err_t seq_counter_init(uint32_t *first_seq);

/** @brief Próximo número da sequência monotónica (um NVS só é gravado uma vez por bloco). */
uint32_t seq_counter_next(void);