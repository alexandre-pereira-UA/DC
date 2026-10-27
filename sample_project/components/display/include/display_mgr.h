#ifndef DISPLAY_MGR_H
#define DISPLAY_MGR_H

#include "esp_err.h"
#include <stdbool.h>

// Cores pré-definidas em formato RGB565
#define COLOR_BLACK       0x0000
#define COLOR_WHITE       0xFFFF
#define COLOR_RED         0xF800
#define COLOR_GREEN       0x07E0
#define COLOR_BLUE        0x001F
#define COLOR_CYAN        0x07FF
#define COLOR_YELLOW      0xFFE0
#define COLOR_DARKGREY    0x31A6

/**
 * @brief Inicializa o controlador ST7735, o PWM do Backlight (RF6) e o ADC do Potenciómetro.
 */
esp_err_t display_init(void);

/**
 * @brief Atualiza a barra de estado (RF2).
 * @param net_status Texto como "OK", "DISC", "CONN"
 * @param ble_status Texto como "ADV", "CONN", "PROV"
 */
void display_update_status(const char *net_status, const char *ble_status);

/**
 * @brief Atualiza os valores dos sensores no ecrã (RF2).
 * @param temp Temperatura em Celsius
 * @param hum Humidade em percentagem
 */
void display_update_sensor_data(float temp, float hum);

/**
 * @brief Mostra o ecrã inicial com ID do Nó no arranque (Requisito pág. 4).
 */
void display_show_boot_screen(uint16_t node_id);

#endif // DISPLAY_MGR_H