#include "dispatcher.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "string.h"
static const char *TAG = "DISPATCH";
typedef struct { MessageBufferHandle_t source; dispatcher_sink_t *sinks; size_t count; } dispatcher_args_t;
static void dispatcher_task(void *arg)
{
    dispatcher_args_t *a = arg;
    sensor_sample_t sample;
    for (;;) {
        if (xMessageBufferReceive(a->source, &sample, sizeof(sample), portMAX_DELAY) != sizeof(sample)) continue;
        for (size_t i = 0; i < a->count; ++i)
            if (a->sinks[i].queue != NULL && xQueueSend(a->sinks[i].queue, &sample, 0) != pdTRUE)
                ESP_LOGW(TAG, "Sink %u full; sample dropped", (unsigned)i);
    }
}
esp_err_t dispatcher_start(MessageBufferHandle_t source, dispatcher_sink_t *sinks, size_t count)
{
    if (source == NULL || sinks == NULL || count == 0) return ESP_ERR_INVALID_ARG;
    dispatcher_args_t *a = pvPortMalloc(sizeof(*a));
    if (a == NULL) return ESP_ERR_NO_MEM;
    a->sinks = pvPortMalloc(sizeof(*sinks) * count);
    if (a->sinks == NULL) { vPortFree(a); return ESP_ERR_NO_MEM; }
    memcpy(a->sinks, sinks, sizeof(*sinks) * count);
    a->source = source; a->count = count;
    return xTaskCreate(dispatcher_task, "sample_dispatch", 4096, a, 5, NULL) == pdPASS ? ESP_OK : ESP_FAIL;
}
