#pragma once

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/**
 * @brief Inicializa o cliente MQTT com o URI lido do config.json (mqtt:// ou ws://)
 * e arranca a telemetry_task que consome dados do sample_hub.
 * 
 * @param sample_queue Fila subscrita no sample_hub para receber sensor_sample_t
 */
esp_err_t telemetry_start(QueueHandle_t sample_queue);