#pragma once
#include <stdint.h>
#include <stdbool.h>

#define SENSOR_DATA_FORMAT_VERSION  1

// Bit 0: 1 = Leitura válida, 0 = Erro de medição
#define SAMPLE_FLAG_VALID           (1u << 0)

typedef struct {
    uint8_t  format_version;
    uint8_t  flags;          /* Flags de estado da amostra */
    int64_t  timestamp_ms;   /* Uptime em ms */
    uint32_t counter;        /* Incrementado em cada tentativa */
    float    temperature;    /* Válido apenas se (flags & SAMPLE_FLAG_VALID) */
    float    humidity;       /* Válido apenas se (flags & SAMPLE_FLAG_VALID) */
} sensor_sample_t;