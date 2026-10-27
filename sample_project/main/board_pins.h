#ifndef BOARD_PINS_H
#define BOARD_PINS_H

#include "driver/gpio.h"

// ==========================================
// 1. I2C - Sensor DHT20 (Lado Esquerdo)
// ==========================================
#define PIN_I2C_SDA         GPIO_NUM_6
#define PIN_I2C_SCL         GPIO_NUM_7

// ==========================================
// 2. LED RGB (WS2812 Onboard DevKitC-1)
// ==========================================
#define PIN_STATUS_LED      GPIO_NUM_8

// ==========================================
// 3. Barramento SPI Partilhado (Lado Direito)
// ==========================================
#define PIN_SPI_MOSI        GPIO_NUM_19
#define PIN_SPI_MISO        GPIO_NUM_20   // Só SD
#define PIN_SPI_CLK         GPIO_NUM_21

// Chip Selects separados
#define PIN_SD_CS           GPIO_NUM_18
#define PIN_TFT_CS          GPIO_NUM_22

// ==========================================
// 4. Linhas do Ecrã TFT ST7735
// ==========================================
#define PIN_TFT_DC          GPIO_NUM_23   // Lado Direito
#define PIN_TFT_RST         GPIO_NUM_11   // Lado Esquerdo (substitui o 14)
#define PIN_TFT_LIT         GPIO_NUM_10   // Lado Esquerdo (PWM para RF6)

// ==========================================
// 5. Potenciómetro (Brilho RF6)
// ==========================================
#define PIN_POTENTIOMETER   GPIO_NUM_0    // ADC1_CH0 (Lado Esquerdo)

// ==========================================
// 6. Botão BOOT
// ==========================================
#define PIN_BUTTON_BOOT     GPIO_NUM_9

#endif // BOARD_PINS_H