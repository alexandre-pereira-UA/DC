#pragma once
#include <stdint.h>
#include <stdbool.h>

#define SENSOR_DATA_FORMAT_VERSION  3

#define SAMPLE_FLAG_VALID           (1u << 0)
#define SAMPLE_FLAG_TIME_VALID      (1u << 1)   


// Guarda os valores, a hora e o estado de uma medição do sensor.
typedef struct {
    int64_t  uptime_ms;         
    int64_t  utc_ms;            
    uint32_t seq;             
    float    temperature;       
    float    humidity;          
    uint8_t  format_version;
    uint8_t  flags;     
} sensor_sample_t;

_Static_assert(sizeof(sensor_sample_t) == 32, "sensor_sample_t size changed: update ADR 0001");