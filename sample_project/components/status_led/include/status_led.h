#pragma once
#include "esp_err.h"

/* RF3: normal = green | error = red | transmission = yellow | provisioning = blue */
typedef enum {
    LED_STATE_NORMAL,
    LED_STATE_ERROR,
    LED_STATE_TRANSMISSION,
    LED_STATE_PROVISIONING
} led_system_state_t;

esp_err_t status_led_init(int gpio_num);
void status_led_set_state(led_system_state_t state);

/* Boot self-test: shows green, yellow, blue and red in sequence (~1.6 s). */
void status_led_selftest(void);

/* Starts the task that derives the LED color from system_status bits.
 * Priority: PROVISIONING (blue) > any error (red) > TX_ACTIVE (yellow) > normal (green). */
esp_err_t status_led_start_task(void);

/* TEMPORARY demo aid: each press of the button cycles
 * (nothing) -> TX_ACTIVE (yellow) -> PROVISIONING (blue) -> (nothing).
 * Remove it when telemetry and BLE set those bits for real. */
esp_err_t status_led_demo_button_start(int gpio_num);
