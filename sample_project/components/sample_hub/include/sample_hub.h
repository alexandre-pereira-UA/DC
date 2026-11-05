#pragma once
#include <stddef.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/message_buffer.h"

#define SAMPLE_HUB_MAX_SUBSCRIBERS 4

/* Creates the Message Buffer (capacity in samples). Call once, first. */
esp_err_t sample_hub_init(size_t buffer_capacity_samples);

/* Write side of the Message Buffer, to be given to the producer (sensor_task). */
MessageBufferHandle_t sample_hub_get_input(void);

/* Each consumer gets its own queue. Call BEFORE sample_hub_start(). */
QueueHandle_t sample_hub_subscribe(const char *name, size_t queue_depth);

/* Starts the dispatcher task: the single reader of the Message Buffer. */
esp_err_t sample_hub_start(void);
