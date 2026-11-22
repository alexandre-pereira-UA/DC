#ifndef STORAGE_H
#define STORAGE_H

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sample_data.h"

#define MOUNT_POINT      "/sdcard"
#define LOG_FILE_PATH    "/sdcard/audit.log"

esp_err_t storage_mount_sd(int cs_pin, SemaphoreHandle_t spi_mutex);
esp_err_t storage_start_task(QueueHandle_t sample_queue, QueueHandle_t log_queue, SemaphoreHandle_t spi_mutex);
esp_err_t storage_get_free_space_mb(uint32_t *total_mb, uint32_t *free_mb);


/** @brief Tarefa notificada (apenas sinal, sem dados) após cada registo guardado. */
esp_err_t storage_set_pending_listener(TaskHandle_t task);

/** @brief Copia até ao número máximo de registos pendentes, começando pelos mais antigos, sem os eliminar. */
esp_err_t storage_peek_pending(sensor_sample_t *out, size_t max, size_t *count);

/** @brief Marca todos os registos pendentes com seq <= seq como entregues (cursor persistido). */
esp_err_t storage_ack_up_to(uint32_t seq);

/** @brief Número de registos armazenados e ainda não confirmados. */
uint32_t storage_get_pending_count(void);

#endif