#pragma once
#include "esp_err.h"

/**
 * @brief Configura o ADC do potenciómetro (oneshot + calibração) e o PWM (LEDC) do pino LIT do TFT.
 * @param pot_gpio    GPIO ligado ao cursor do potenciómetro (compatível com ADC1).
 * @param lit_gpio    GPIO ligado ao pino LIT (iluminação) do ecrã TFT.
 * @param button_gpio não usado (o ecrã está sempre aceso); mantido por compatibilidade.
 */
esp_err_t backlight_init(int pot_gpio, int lit_gpio, int button_gpio);

/** @brief Inicia a backlight_task: brilho pelo potenciómetro (RF6). */
esp_err_t backlight_start_task(void);
