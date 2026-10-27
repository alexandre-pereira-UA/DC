#ifndef SENSOR_DATA_H
#define SENSOR_DATA_H

#include <stdint.h>

#define SENSOR_DATA_FORMAT_VERSION  1

typedef struct {
    uint8_t format_version;  // Obrigatório pelo PDF
    int64_t timestamp_ms;
    uint32_t counter;
    float temperature;
    float humidity;
} sensor_sample_t;

#endif // SENSOR_DATA_H