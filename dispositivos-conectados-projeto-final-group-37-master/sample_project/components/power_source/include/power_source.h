#pragma once
#include <stdint.h>
#include "esp_err.h"

/**
 * RF19: nível de carga da fonte de alimentação.
 *   "usb"       : alimentado por USB, sem bateria -> 100 % (indicação do docente)
 *   "simulated" : bateria virtual, descarregada com a corrente de cada estado (power.*_ma no config)
 * Sem tarefa nem temporizador: a descarga é integrada em cada leitura do nível.
 */
esp_err_t   power_source_init(void);

/** Nível de 0 a 100 %. Seguro de chamar de qualquer tarefa. */
uint8_t     power_source_get_level(void);

/** "usb" ou "simulated" */
const char *power_source_name(void);
