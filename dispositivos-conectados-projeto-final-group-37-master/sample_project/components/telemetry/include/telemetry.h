#pragma once

#include "esp_err.h"

/**
 * @brief Starts telemetry (MQTT over mqtt:// or ws://) and its task.
 *
 */
esp_err_t telemetry_start(void);