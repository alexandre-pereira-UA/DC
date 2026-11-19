#pragma once
#include "esp_err.h"

typedef enum {
    LED_STATE_NORMAL,
    LED_STATE_ERROR,
    LED_STATE_TRANSMISSION,
    LED_STATE_PROVISIONING
} led_system_state_t;

esp_err_t status_led_init(int gpio_num);
void status_led_set_state(led_system_state_t state);

void status_led_selftest(void);

esp_err_t status_led_start_task(void);


esp_err_t status_led_demo_button_start(int gpio_num);
