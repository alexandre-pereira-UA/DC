#pragma once
#include "esp_err.h"

/**
 * @brief Configura o ADC do potenciómetro (oneshot + calibração) e o
 *        canal PWM do LEDC que controla o pino que controla a iluminação do TFT.
 * @param pot_gpio GPIO ligado ao cursor do potenciómetro (compatível com ADC1).
 * @param lit_gpio GPIO ligado ao pino LIT (iluminação) do ecrã TFT.
 */
esp_err_t backlight_init(int pot_gpio, int lit_gpio);

/** @brief Inicia a tarefa backlight_task: lê o potenciómetro e atualiza a relação de ciclo do PWM. */
esp_err_t backlight_start_task(void);