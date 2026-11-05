#ifndef STORAGE_H
#define STORAGE_H
#include "esp_err.h"
#include "sensor_data.h"
#include <stdbool.h>
esp_err_t storage_init(int cs_pin);
esp_err_t storage_append_sample(const sensor_sample_t *sample);
bool storage_is_available(void);
#endif
