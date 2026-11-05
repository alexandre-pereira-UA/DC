#ifndef DISPATCHER_H
#define DISPATCHER_H
#include "esp_err.h"
#include "freertos/queue.h"
#include "freertos/message_buffer.h"
#include "sensor_data.h"
#include <stddef.h>
typedef struct { QueueHandle_t queue; } dispatcher_sink_t;
esp_err_t dispatcher_start(MessageBufferHandle_t acquisition, dispatcher_sink_t *sinks, size_t sink_count);
#endif
