#ifndef BOARD_PINS_H
#define BOARD_PINS_H

#include "driver/gpio.h"

#define PIN_I2C_SDA         GPIO_NUM_6
#define PIN_I2C_SCL         GPIO_NUM_7

#define PIN_STATUS_LED      GPIO_NUM_8

#define PIN_SPI_MOSI        GPIO_NUM_19
#define PIN_SPI_MISO        GPIO_NUM_20   
#define PIN_SPI_CLK         GPIO_NUM_21

#define PIN_SD_CS           GPIO_NUM_18
#define PIN_TFT_CS          GPIO_NUM_22


#define PIN_TFT_DC          GPIO_NUM_23   
#define PIN_TFT_RST         GPIO_NUM_11   
#define PIN_TFT_LIT         GPIO_NUM_10   


#define PIN_POTENTIOMETER   GPIO_NUM_0    

#define PIN_BUTTON_BOOT     GPIO_NUM_9

#endif 