#pragma once
#include <stdint.h>
#include <stdbool.h>

#define SENSOR_DATA_FORMAT_VERSION  1

#define SAMPLE_FLAG_VALID           (1u << 0)

typedef struct {
    uint8_t  format_version;
    uint8_t  flags;          
    int64_t  timestamp_ms;   
    uint32_t counter;        
    float    temperature;    
    float    humidity;       
} sensor_sample_t;