#ifndef STORAGE_H
#define STORAGE_H

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#define MOUNT_POINT         "/sdcard"
#define CSV_FILE_PATH       "/sdcard/readings.csv"
#define LOG_FILE_PATH       "/sdcard/audit.log"

/**
 * @brief Inicializa o cartão SD no barramento SPI partilhado.
 * @param cs_pin Pino Chip Select do microSD (GPIO 18)
 * @param spi_mutex Mutex de proteção do SPI partilhado
 */
esp_err_t storage_mount_sd(int cs_pin, SemaphoreHandle_t spi_mutex);

/**
 * @brief Inicia a storage_task para escrita de CSV e Audit Log.
 * @param sample_queue Fila de receção de amostras
 * @param log_queue Fila de receção de eventos de log
 */
esp_err_t storage_start_task(QueueHandle_t sample_queue, QueueHandle_t log_queue, SemaphoreHandle_t spi_mutex);

/**
 * @brief Obtém o espaço total e livre no cartão microSD em Megabytes.
 */
esp_err_t storage_get_free_space_mb(uint32_t *total_mb, uint32_t *free_mb);

#endif // STORAGE_H