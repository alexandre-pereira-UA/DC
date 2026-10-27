#ifndef STATUS_LED_H
#define STATUS_LED_H

#include "esp_err.h"

typedef enum {
    LED_STATE_NORMAL,       // Verde
    LED_STATE_ERROR,        // Vermelho
    LED_STATE_TRANSMISSION, // Amarelo
    LED_STATE_PROVISIONING  // Azul
} led_system_state_t;

// Inicializa o LED no GPIO pretendido (GPIO 8 na placa ESP32-C6 DevKitC-1)
esp_err_t status_led_init(int gpio_num);

// Define o estado do sistema (thread-safe)
void status_led_set_state(led_system_state_t state);

#endif // STATUS_LED_H