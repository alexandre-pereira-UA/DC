#pragma once
#include <stdint.h>
#include <stdbool.h>

#define SENSOR_DATA_FORMAT_VERSION  2

#define SAMPLE_FLAG_VALID           (1u << 0)   /* measurement succeeded */
#define SAMPLE_FLAG_TIME_VALID      (1u << 1)   /* utc_ms comes from a synchronised clock */

/* Largest member first: 32 bytes, no internal padding (ADR 0001). */
typedef struct {
    int64_t  uptime_ms;         /* ms since boot */
    int64_t  utc_ms;            /* ms since 1970-01-01 UTC; 0 when TIME_VALID is not set */
    uint32_t seq;               /* monotonic across reboots (RF4') */
    float    temperature;       /* degrees Celsius */
    float    humidity;          /* % RH */
    uint8_t  format_version;
    uint8_t  flags;
} sensor_sample_t;

_Static_assert(sizeof(sensor_sample_t) == 32, "sensor_sample_t size changed: update ADR 0001");