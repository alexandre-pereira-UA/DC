#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "sample_data.h"

/* All functions access the SD card: the caller must hold the SPI mutex. */
esp_err_t squeue_open(void);                                  /* scan, repair, load cursor */
void      squeue_close(void);                                 /* card lost */
esp_err_t squeue_append(const sensor_sample_t *sample);       /* append + fsync */
esp_err_t squeue_peek(sensor_sample_t *out, size_t max, size_t *count);
esp_err_t squeue_ack_up_to(uint32_t seq, size_t *acked);      /* advance + persist cursor */
esp_err_t squeue_delete_acked_segments(size_t *deleted);
uint32_t  squeue_pending(void);