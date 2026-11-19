#pragma once

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/**
 * @brief Inicia o subsistema de telemetria remota (MQTT/WS) e a sua tarefa consumidora.
 * @param sample_queue Fila subscrita no sample_hub (profundidade 16).
 */
esp_err_t telemetry_start(QueueHandle_t sample_queue);