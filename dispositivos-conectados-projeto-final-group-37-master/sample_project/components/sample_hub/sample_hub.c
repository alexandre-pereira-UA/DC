#include "sample_hub.h"
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "sample_data.h"
#include "oplog.h"

static const char *TAG = "SAMPLE_HUB";

typedef struct {
    char          name[16];   
    QueueHandle_t queue;      
    uint32_t      dropped;   
} subscriber_t;

static MessageBufferHandle_t s_buffer = NULL;
static subscriber_t s_subs[SAMPLE_HUB_MAX_SUBSCRIBERS];
static size_t s_sub_count = 0;

// Retira as leituras do buffer e envia uma cópia para cada fila inscrita.
static void dispatcher_task(void *arg) {
    (void)arg;
    sensor_sample_t sample;
    for (;;) {
        size_t n = xMessageBufferReceive(s_buffer, &sample, sizeof(sample), portMAX_DELAY);
        if (n != sizeof(sample)) {
            continue;                     
        }
        for (size_t i = 0; i < s_sub_count; i++) {
            if (xQueueSend(s_subs[i].queue, &sample, 0) != pdTRUE) {
                s_subs[i].dropped++;
                if (s_subs[i].dropped == 1 || (s_subs[i].dropped % 100) == 0) {
                    char msg[64];
                    snprintf(msg, sizeof(msg), "Queue '%s' full, dropped: %lu",
                             s_subs[i].name, (unsigned long)s_subs[i].dropped);
                
                    ESP_LOGW(TAG, "%s (seq %lu)", msg, (unsigned long)sample.seq);
                    oplog_log(OPLOG_LEVEL_WARN, OPLOG_HUB_QUEUE_FULL, msg);
                }
            }
        }
    }
}

// Cria o buffer usado para receber as medições.
esp_err_t sample_hub_init(size_t buffer_capacity_samples) {
    s_buffer = xMessageBufferCreate(buffer_capacity_samples * (sizeof(sensor_sample_t) + sizeof(size_t)));
    return s_buffer ? ESP_OK : ESP_ERR_NO_MEM;
}

// Devolve o buffer onde o sensor envia as medições.
MessageBufferHandle_t sample_hub_get_input(void) {
    return s_buffer;
}

// Cria uma fila para receber as medições enviadas pelo hub.
QueueHandle_t sample_hub_subscribe(const char *name, size_t queue_depth) {
    if (s_sub_count >= SAMPLE_HUB_MAX_SUBSCRIBERS) {
        return NULL;
    }
    QueueHandle_t q = xQueueCreate(queue_depth, sizeof(sensor_sample_t));
    if (q == NULL) {
        return NULL;
    }
    strncpy(s_subs[s_sub_count].name, name ? name : "?", sizeof(s_subs[0].name) - 1);
    s_subs[s_sub_count].queue = q;
    s_subs[s_sub_count].dropped = 0;
    s_sub_count++;
    return q;
}

// Inicia a tarefa que distribui as medições pelas filas.
esp_err_t sample_hub_start(void) {
    return (xTaskCreate(dispatcher_task, "dispatcher_task", 4096, NULL, 5, NULL) == pdPASS) ? ESP_OK : ESP_FAIL;
}