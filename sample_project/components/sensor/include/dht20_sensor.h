#ifndef DHT20_SENSOR_H
#define DHT20_SENSOR_H

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/message_buffer.h"

// Inicializa o barramento I2C e adiciona o DHT20
esp_err_t dht20_init(int sda_pin, int scl_pin);

// Inicia a tarefa de aquisição ligada ao Message Buffer
esp_err_t dht20_start_task(MessageBufferHandle_t msg_buffer, uint32_t period_seconds);

// Permite alterar o período em tempo de execução sem recompilar [1 a 3600 s]
esp_err_t dht20_set_period(uint32_t period_seconds);

#endif // DHT20_SENSOR_H