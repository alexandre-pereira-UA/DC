#pragma once
#include <stddef.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/message_buffer.h"

#define SAMPLE_HUB_MAX_SUBSCRIBERS 4

esp_err_t sample_hub_init(size_t buffer_capacity_samples);

MessageBufferHandle_t sample_hub_get_input(void);

QueueHandle_t sample_hub_subscribe(const char *name, size_t queue_depth);

esp_err_t sample_hub_start(void);
