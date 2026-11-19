#pragma once

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/**
 * @brief Inicia a pilha BLE (NimBLE), serviço ESS e a tarefa consumidora.
 * @param sample_queue Fila subscrita no sample_hub para receção de amostras ambientais.
 */
esp_err_t ble_start(QueueHandle_t sample_queue);