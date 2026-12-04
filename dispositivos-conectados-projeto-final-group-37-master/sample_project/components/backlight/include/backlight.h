#pragma once
#include "esp_err.h"

/**
 * @brief Configura o ADC do potenciómetro (oneshot + calibração), o PWM (LEDC) do pino LIT do TFT
 *        e o botão que repõe o brilho (RF11).
 * @param pot_gpio    GPIO ligado ao cursor do potenciómetro (compatível com ADC1).
 * @param lit_gpio    GPIO ligado ao pino LIT (iluminação) do ecrã TFT.
 * @param button_gpio botão que repõe o brilho normal (BOOT); -1 para não usar.
 */
esp_err_t backlight_init(int pot_gpio, int lit_gpio, int button_gpio);

/**
 * @brief Inicia a backlight_task: brilho pelo potenciómetro (RF6) e brilho mínimo sem
 *        interação quando o período de amostragem é longo (RF11).
 */
esp_err_t backlight_start_task(void);

/**
 * @brief Avisa que há uma leitura nova no ecrã: repõe o brilho normal durante alguns segundos.
 *        Chamado pelo display; só é sinal (não leva dados).
 */
void backlight_wake(void);