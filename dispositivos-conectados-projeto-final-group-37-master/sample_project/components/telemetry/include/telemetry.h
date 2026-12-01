#pragma once
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/**
 * @brief Arranca a telemetria.
 * @param live_queue fila do dispatcher com cada leitura nova (RF14: observadores CoAP);
 *                   pode ser NULL
 */
esp_err_t telemetry_start(QueueHandle_t live_queue);