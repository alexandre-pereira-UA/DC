#pragma once
#include "esp_err.h"

/** @brief Configura o LED RGB WS2812 (RMT) e apresenta o estado normal. */
esp_err_t status_led_init(int gpio_num);

/** @brief Autoteste de arranque: verde, amarelo, azul, vermelho (~1,6 s), depois volta ao normal. */
void status_led_selftest(void);

/** @brief Inicia a tarefa que espelha o «system_status» no LED. */
esp_err_t status_led_start_task(void);