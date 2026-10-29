#ifndef DISPLAY_MGR_H
#define DISPLAY_MGR_H

#include "esp_err.h"
#include <stdbool.h>

#define COLOR_BLACK       0x0000
#define COLOR_WHITE       0xFFFF
#define COLOR_RED         0xF800
#define COLOR_GREEN       0x07E0
#define COLOR_BLUE        0x001F
#define COLOR_CYAN        0x07FF
#define COLOR_YELLOW      0xFFE0
#define COLOR_DARKGREY    0x31A6

/**
 * @brief 
 */
esp_err_t display_init(void);

/**
 * @brief 
 * @param net_status 
 * @param ble_status 
 */
void display_update_status(const char *net_status, const char *ble_status);

/**
 * @brief 
 * @param temp 
 * @param hum 
 */
void display_update_sensor_data(float temp, float hum);

/**
 * @brief 
 */
void display_show_boot_screen(uint16_t node_id);

#endif 