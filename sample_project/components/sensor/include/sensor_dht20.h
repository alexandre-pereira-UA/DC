#ifndef DHT20_SENSOR_H
#define DHT20_SENSOR_H

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/message_buffer.h"

esp_err_t dht20_init(int sda_pin, int scl_pin);

esp_err_t dht20_start_task(MessageBufferHandle_t msg_buffer, uint32_t period_seconds);

esp_err_t dht20_set_period(uint32_t period_seconds);

#endif 