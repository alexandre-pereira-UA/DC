#pragma once
#include "esp_err.h"

/**
 * @brief Configura o ADC do potenciómetro (oneshot + calibração), o PWM (LEDC) do pino LIT do TFT
 *        e o botão que acorda o ecrã (RF11).
 * @param pot_gpio    GPIO ligado ao cursor do potenciómetro (compatível com ADC1).
 * @param lit_gpio    GPIO ligado ao pino LIT (iluminação) do ecrã TFT.
 * @param button_gpio botão que acende o ecrã (BOOT); -1 para não usar.
 */
esp_err_t backlight_init(int pot_gpio, int lit_gpio, int button_gpio);

/** @brief Inicia a backlight_task: brilho pelo potenciómetro (RF6) e apagar o ecrã por inatividade (RF11). */
esp_err_t backlight_start_task(void);
