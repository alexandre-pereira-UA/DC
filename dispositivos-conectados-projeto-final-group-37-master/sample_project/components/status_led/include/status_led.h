#pragma once
#include "esp_err.h"

/** @brief Configures the WS2812 RGB LED (RMT) and shows the normal state. */
esp_err_t status_led_init(int gpio_num);

/** @brief Boot self-test: green, yellow, blue, red (~1.6 s), then back to normal. */
void status_led_selftest(void);

/** @brief Starts the task that mirrors system_status on the LED. */
esp_err_t status_led_start_task(void);