#pragma once
#include "driver/gpio.h"

// Pinos usados pelos vários componentes da placa.
// I2C
#define PIN_I2C_SDA         GPIO_NUM_6
#define PIN_I2C_SCL         GPIO_NUM_7

// LED
#define PIN_STATUS_LED      GPIO_NUM_8

// SPI
#define PIN_SPI_MOSI        GPIO_NUM_19
#define PIN_SPI_MISO        GPIO_NUM_20   
#define PIN_SPI_CLK         GPIO_NUM_21

// Cartão SD
#define PIN_SD_CS           GPIO_NUM_18
#define PIN_TFT_CS          GPIO_NUM_22

// Display TFT
#define PIN_TFT_DC          GPIO_NUM_23   
#define PIN_DC              PIN_TFT_DC

#define PIN_TFT_RST         GPIO_NUM_11   
#define PIN_RST             PIN_TFT_RST

#define PIN_TFT_LIT         GPIO_NUM_10   
#define PIN_LIT             PIN_TFT_LIT

// Potenciómetro
#define PIN_POTENTIOMETER   GPIO_NUM_0    
#define PIN_BUTTON_BOOT     GPIO_NUM_9

// Marcador para a entrada digital D0 da PPK2 
#define PIN_PPK_MARKER      GPIO_NUM_4    