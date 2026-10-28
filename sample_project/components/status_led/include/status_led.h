#ifndef STATUS_LED_H
#define STATUS_LED_H

#include "esp_err.h"

typedef enum {
    LED_STATE_NORMAL,       
    LED_STATE_ERROR,        
    LED_STATE_TRANSMISSION, 
    LED_STATE_PROVISIONING  
} led_system_state_t;

esp_err_t status_led_init(int gpio_num);

void status_led_set_state(led_system_state_t state);

#endif // STATUS_LED_H