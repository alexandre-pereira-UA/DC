#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "sample_data.h"

esp_err_t squeue_open(void);                                  
void      squeue_close(void);                               
esp_err_t squeue_append(const sensor_sample_t *sample);       
esp_err_t squeue_peek(sensor_sample_t *out, size_t max, size_t *count);
esp_err_t squeue_ack_up_to(uint32_t seq, size_t *acked);      
esp_err_t squeue_delete_acked_segments(size_t *deleted);
uint32_t  squeue_pending(void);