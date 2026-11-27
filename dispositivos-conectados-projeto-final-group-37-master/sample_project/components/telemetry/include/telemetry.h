#pragma once

#include "esp_err.h"

/**
 * @brief Inicia a telemetria (MQTT através de mqtt:// ou ws://) e a respetiva tarefa.
 *
 */
esp_err_t telemetry_start(void);