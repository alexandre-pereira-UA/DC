#ifndef NETWORK_H
#define NETWORK_H
#include "esp_err.h"
#include "sensor_data.h"
#include "config_manager.h"
#include <stdbool.h>
esp_err_t network_start(const econode_config_t *config);
esp_err_t network_publish_sample(const sensor_sample_t *sample);
bool network_is_connected(void);
#endif
