#ifndef DISPLAY_MGR_H
#define DISPLAY_MGR_H

#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#define COLOR_BLACK       0x0000
#define COLOR_WHITE       0xFFFF
#define COLOR_RED         0xF800
#define COLOR_GREEN       0x07E0
#define COLOR_BLUE        0x001F
#define COLOR_CYAN        0x07FF
#define COLOR_YELLOW      0xFFE0
#define COLOR_DARKGREY    0x31A6

void display_set_spi_mutex(SemaphoreHandle_t mutex);

esp_err_t display_init(void);

/**
 * @brief Ecrã de arranque com parametros.
 * @param node_id 1036
 * @param topic_base "econode/1036/"
 * @param uuid_base UUID base do serviço BLE proprietário
 */
void display_show_boot_screen(uint16_t node_id, const char *topic_base, const char *uuid_base);

/**
 * @p sample_queue 
 */
esp_err_t display_start(QueueHandle_t sample_queue);

#endif
