#pragma once

#include "esp_err.h"
#include <stdbool.h>

/**
 * @brief Inicializa a pilha de rede e o driver Wi-Fi em modo Station.
 * @return ESP_OK em caso de sucesso.
 */
esp_err_t wifi_manager_init(void);

/**
 * @brief Inicia a ligação Wi-Fi.
 * Se existirem credenciais válidas no config.json, associa-se ao AP.
 * @return ESP_OK se iniciado com sucesso.
 */
esp_err_t wifi_manager_start(void);

/**
 * @brief Devolve verdadeiro se o nó estiver ligado ao AP e com IP atribuído.
 */
bool wifi_manager_is_connected(void);