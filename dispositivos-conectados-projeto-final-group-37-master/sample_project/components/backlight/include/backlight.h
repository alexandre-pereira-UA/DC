#pragma once
#include "esp_err.h"

/**
 * @brief Configures the potentiometer ADC (oneshot + calibration) and the
 *        LEDC PWM channel that drives the TFT backlight pin (RF6).
 * @param pot_gpio GPIO wired to the potentiometer wiper (ADC1 capable)
 * @param lit_gpio GPIO wired to the TFT LIT (backlight) pin
 */
esp_err_t backlight_init(int pot_gpio, int lit_gpio);

/** @brief Starts backlight_task: reads the pot and updates the PWM duty. */
esp_err_t backlight_start_task(void);