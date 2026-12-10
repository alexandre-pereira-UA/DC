#include "display.h"
#include "board_pins.h"
#include "sample_data.h"
#include "system_status.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "power_source.h"
#include "backlight.h"                       
#include <string.h>
#include <stdio.h>
#include <stdbool.h>
#include <ctype.h>

static const char *TAG = "DISPLAY";

#define LCD_WIDTH       160
#define LCD_HEIGHT      80
#define COL_OFFSET      1       
#define ROW_OFFSET      26
#define ROW_PEND_Y      57
#define ROW_BATT_Y      70        

#define BAR_HEIGHT      15      
#define CONTENT_Y0      16
#define CONTENT_Y1      (LCD_HEIGHT - 1)
#define COLOR_BAR_BG    0x0010

#define TABLE_HEADER_Y  17
#define TABLE_LINE_Y    27     
#define TABLE_COL_X     80    
#define VALUE_X         84
#define ROW_TEMP_Y      31
#define ROW_HUMD_Y      44
#define ROW_H           8       

#define SPI_WAIT_MS     1000
#define LCD_REFRESH_MS  10000   

static spi_device_handle_t s_spi_dev = NULL;
static uint16_t s_framebuffer[LCD_WIDTH * LCD_HEIGHT];
static SemaphoreHandle_t s_spi_mutex = NULL;
static QueueHandle_t s_sample_queue = NULL;
static SemaphoreHandle_t s_status_changed = NULL;

static char s_shown_temp[24] = "";                  
static char s_shown_hum[24] = "";
static char s_shown_pending[24] = "";
static char s_shown_batt[24] = "";          

static const uint8_t font5x7[][5] = {
    {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},
    {0x14,0x7F,0x14,0x7F,0x14},{0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},
    {0x36,0x49,0x55,0x22,0x50},{0x00,0x05,0x03,0x00,0x00},{0x00,0x1C,0x22,0x41,0x00},
    {0x00,0x41,0x22,0x1C,0x00},{0x14,0x08,0x3E,0x08,0x14},{0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x60,0x60,0x00,0x00},
    {0x20,0x10,0x08,0x04,0x02},{0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},{0x18,0x14,0x12,0x7F,0x10},
    {0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x00,0x36,0x36,0x00,0x00},
    {0x00,0x56,0x36,0x00,0x00},{0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14},
    {0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x51,0x09,0x06},{0x32,0x49,0x79,0x41,0x3E},
    {0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},
    {0x3E,0x41,0x49,0x49,0x7A},{0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},
    {0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},
    {0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},
    {0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},{0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},{0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x7F,0x00},{0x04,0x02,0x01,0x02,0x04},
    {0x40,0x40,0x40,0x40,0x40},{0x00,0x01,0x02,0x04,0x00}
};

// Guarda o bloqueio usado para partilhar o SPI.
void display_set_spi_mutex(SemaphoreHandle_t mutex) {
    s_spi_mutex = mutex;
}


// Envia um comando para o ecrã.
static void lcd_cmd(uint8_t cmd) {
    gpio_set_level(PIN_DC, 0);
    spi_transaction_t t = {
        .length = 8,
        .tx_buffer = &cmd,
    };
    esp_err_t err = spi_device_polling_transmit(s_spi_dev, &t);
    if (err != ESP_OK) ESP_LOGE(TAG, "LCD cmd/data failed: %s", esp_err_to_name(err));
}

// Envia dados para o ecrã.
static void lcd_data(const uint8_t *data, int len) {
    if (len <= 0) return;
    gpio_set_level(PIN_DC, 1);
    spi_transaction_t t = {
        .length = len * 8,
        .tx_buffer = data,
    };
    esp_err_t err = spi_device_polling_transmit(s_spi_dev, &t);
    if (err != ESP_OK) ESP_LOGE(TAG, "LCD cmd/data failed: %s", esp_err_to_name(err));
}

// Define a área do ecrã que vai receber dados.
static void lcd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    uint8_t caset[4] = {0, (uint8_t)(x0 + COL_OFFSET), 0, (uint8_t)(x1 + COL_OFFSET)};
    uint8_t raset[4] = {0, (uint8_t)(y0 + ROW_OFFSET), 0, (uint8_t)(y1 + ROW_OFFSET)};
    lcd_cmd(0x2A); lcd_data(caset, 4);
    lcd_cmd(0x2B); lcd_data(raset, 4);
    lcd_cmd(0x2C);
}


// Envia as linhas indicadas da tabela para o ecrã.
static bool lcd_flush_rows(int y0, int y1) {
    if (y0 < 0) {
        y0 = 0;
    }
    if (y1 > LCD_HEIGHT - 1) {
        y1 = LCD_HEIGHT - 1;
    }
    if (y0 > y1) return true;
    if (s_spi_mutex && xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(SPI_WAIT_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "SPI busy: rows %d-%d not sent", y0, y1);
        return false;
    }

    lcd_set_window(0, (uint16_t)y0, LCD_WIDTH - 1, (uint16_t)y1);
    gpio_set_level(PIN_DC, 1);
    spi_transaction_t t = {
        .length = (size_t)(y1 - y0 + 1) * LCD_WIDTH * 16,
        .tx_buffer = &s_framebuffer[y0 * LCD_WIDTH],
    };

    esp_err_t err = spi_device_transmit(s_spi_dev, &t);

    if (s_spi_mutex) {
        xSemaphoreGive(s_spi_mutex);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD transmit failed (rows %d-%d): %s", y0, y1, esp_err_to_name(err));
        return false;                       
    }
    return true;
}

// Envia todo a tabela para o ecrã.
static void lcd_flush(void) {
    lcd_flush_rows(0, LCD_HEIGHT - 1);
}


// Desenha um ponto na tabela do ecrã.
static void draw_pixel(int x, int y, uint16_t color) {
    if (x < 0 || x >= LCD_WIDTH || y < 0 || y >= LCD_HEIGHT) return;
    s_framebuffer[y * LCD_WIDTH + x] = (color >> 8) | (color << 8);
}

// Preenche uma área com a cor indicada.
static void fill_rect(int x, int y, int w, int h, uint16_t color) {
    for (int j = y; j < y + h; j++) {
        for (int i = x; i < x + w; i++) {
            draw_pixel(i, j, color);
        }
    }
}


// Desenha uma letra ou símbolo.
static void draw_char(int x, int y, char c, uint16_t color, uint8_t scale) {
    c = toupper((unsigned char)c);
    if (c < 32 || c > 90) c = ' ';
    const uint8_t *glyph = font5x7[c - 32];
    for (int i = 0; i < 5; i++) {
        uint8_t line = glyph[i];
        for (int j = 0; j < 8; j++) {
            if (line & 0x1) {
                if (scale == 1) {
                    draw_pixel(x + i, y + j, color);
                } else {
                    fill_rect(x + i * scale, y + j * scale, scale, scale, color);
                }
            }
            line >>= 1;
        }
    }
}

// Desenha várias letras seguidas.
static void draw_string(int x, int y, const char *str, uint16_t color, uint8_t scale) {
    while (*str) {
        draw_char(x, y, *str, color, scale);
        x += (6 * scale);
        str++;
    }
}

// Apaga a área principal do ecrã.
static void clear_content(void) {
    fill_rect(0, CONTENT_Y0, LCD_WIDTH, LCD_HEIGHT - CONTENT_Y0, COLOR_BLACK);
}


// Prepara o ecrã e atualiza a tabela completo.
static void lcd_refresh(void) {
    if (s_spi_mutex && xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(SPI_WAIT_MS)) != pdTRUE) return;
    lcd_cmd(0x11);                                  
    if (s_spi_mutex) xSemaphoreGive(s_spi_mutex);

    if (s_spi_mutex && xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(SPI_WAIT_MS)) != pdTRUE) return;
    uint8_t colmod = 0x05;
    uint8_t madctl = 0xA8;
    lcd_cmd(0x3A); lcd_data(&colmod, 1);           
    lcd_cmd(0x36); lcd_data(&madctl, 1);
    lcd_cmd(0x21);
    lcd_cmd(0x29);
    if (s_spi_mutex) xSemaphoreGive(s_spi_mutex);

    lcd_flush();                                    
}


// Prepara o ecrã e o barramento SPI.
esp_err_t display_init(void) {
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << PIN_DC) | (1ULL << PIN_RST),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&io_conf);

    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 8 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = PIN_TFT_CS,
        .queue_size = 7,
    };
    esp_err_t ret = spi_bus_add_device(SPI2_HOST, &devcfg, &s_spi_dev);
    if (ret != ESP_OK) return ret;

    lcd_cmd(0x01); vTaskDelay(pdMS_TO_TICKS(150));
    lcd_cmd(0x11); vTaskDelay(pdMS_TO_TICKS(200));

    uint8_t colmod = 0x05;
    lcd_cmd(0x3A); lcd_data(&colmod, 1);

    uint8_t madctl = 0xA8;
    lcd_cmd(0x36); lcd_data(&madctl, 1);

    lcd_cmd(0x21);
    lcd_cmd(0x29); vTaskDelay(pdMS_TO_TICKS(100));

    fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, COLOR_BLACK);
    lcd_flush();

    ESP_LOGI(TAG, "Display subsystem ready.");
    return ESP_OK;
}

// Mostra o identificador e os dados iniciais do dispositivo.
void display_show_boot_screen(uint16_t node_id, const char *topic_base, const char *uuid_base) {
    fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, COLOR_BLACK);

    draw_string(6, 4, "ECONODE MONITOR", COLOR_CYAN, 1);

    char buf_id[24];
    snprintf(buf_id, sizeof(buf_id), "ID: %u", node_id);
    draw_string(6, 16, buf_id, COLOR_YELLOW, 1);

    char buf_topic[32];
    snprintf(buf_topic, sizeof(buf_topic), "TOPIC: %s", topic_base ? topic_base : "N/A");
    draw_string(6, 28, buf_topic, COLOR_WHITE, 1);

    draw_string(6, 40, "UUID BASE:", COLOR_GREEN, 1);
    if (uuid_base && strlen(uuid_base) >= 36) {
        char uuid_part1[20];
        char uuid_part2[20];
        snprintf(uuid_part1, sizeof(uuid_part1), "%.18s", uuid_base);
        snprintf(uuid_part2, sizeof(uuid_part2), "%s", uuid_base + 18);
        draw_string(6, 52, uuid_part1, COLOR_GREEN, 1);
        draw_string(6, 62, uuid_part2, COLOR_GREEN, 1);
    } else {
        draw_string(6, 52, uuid_base ? uuid_base : "N/A", COLOR_GREEN, 1);
    }

    lcd_flush();
}


// Atualiza a barra de estado da rede, BLE e cartão SD.
static void display_update_status(const char *net, const char *ble, const char *sd, bool sd_bad) {
    fill_rect(0, 0, LCD_WIDTH, 14, COLOR_BAR_BG);

    char bar[24];
    snprintf(bar, sizeof(bar), "WIFI:%-3s BLE:%-3s", net, ble);
    draw_string(4, 3, bar, COLOR_CYAN, 1);

    char sd_txt[8];
    snprintf(sd_txt, sizeof(sd_txt), "SD:%s", sd);
    draw_string(4 + 17 * 6, 3, sd_txt, sd_bad ? COLOR_RED : COLOR_GREEN, 1);

    fill_rect(0, 14, LCD_WIDTH, 1, COLOR_WHITE);
    lcd_flush_rows(0, BAR_HEIGHT - 1);            
}


// Desenha os títulos e as linhas da tabela de medições.
static void draw_table(void) {
    clear_content();
    draw_string(4, TABLE_HEADER_Y, "SENSOR", COLOR_WHITE, 1);
    draw_string(VALUE_X, TABLE_HEADER_Y, "VALUE", COLOR_WHITE, 1);
    fill_rect(0, TABLE_LINE_Y, LCD_WIDTH, 1, COLOR_WHITE);
    fill_rect(TABLE_COL_X, CONTENT_Y0, 1, LCD_HEIGHT - CONTENT_Y0, COLOR_WHITE);
    draw_string(4, ROW_TEMP_Y, "TEMP", COLOR_GREEN, 1);
    draw_string(4, ROW_HUMD_Y, "HUMD", COLOR_GREEN, 1);
    draw_string(4, ROW_PEND_Y, "PEND", COLOR_GREEN, 1);
    draw_string(4, ROW_BATT_Y, "BATTERY", COLOR_GREEN, 1);
    s_shown_temp[0] = '\0';                        
    s_shown_hum[0] = '\0';
    s_shown_pending[0] = '\0';
    s_shown_batt[0] = '\0'; 
    lcd_flush_rows(CONTENT_Y0, CONTENT_Y1);
}


// Atualiza uma célula se o texto apresentado tiver mudado.
static void update_cell(int y, const char *text, uint16_t color, char *shown, size_t shown_len) {
    if (strcmp(text, shown) == 0) return;
    fill_rect(TABLE_COL_X + 1, y, LCD_WIDTH - TABLE_COL_X - 1, ROW_H, COLOR_BLACK);
    draw_string(VALUE_X, y, text, color, 1);
    if (lcd_flush_rows(y, y + ROW_H - 1)) {
        snprintf(shown, shown_len, "%s", text);
    } else {
        shown[0] = '\0';                            
    }
}

// Mostra a temperatura e a humidade da medição.
static void values_show(const sensor_sample_t *sample) {
    char t[24], h[24];
    uint16_t color = COLOR_YELLOW;

    if (sample == NULL) {
        snprintf(t, sizeof(t), "--");
        snprintf(h, sizeof(h), "--");
    } else if (!(sample->flags & SAMPLE_FLAG_VALID)) {
        snprintf(t, sizeof(t), "ERR");
        snprintf(h, sizeof(h), "ERR");
        color = COLOR_RED;
    } else {
        snprintf(t, sizeof(t), "%.1f C", sample->temperature);
        snprintf(h, sizeof(h), "%.1f %%", sample->humidity);
    }
    update_cell(ROW_TEMP_Y, t, color, s_shown_temp, sizeof(s_shown_temp));
    update_cell(ROW_HUMD_Y, h, color, s_shown_hum, sizeof(s_shown_hum));
}

// Mostra quantas medições estão por enviar.
static void show_pending(void) {
    char p[24];
    uint16_t color = COLOR_YELLOW;
    if (system_status_get() & SYS_STATUS_SD_ERROR) {
        snprintf(p, sizeof(p), "--");                
        color = COLOR_RED;
    } else {
        snprintf(p, sizeof(p), "%lu", (unsigned long)system_status_get_pending());
    }
    update_cell(ROW_PEND_Y, p, color, s_shown_pending, sizeof(s_shown_pending));
}

// Mostra o nível da bateria.
static void show_battery(void) {
    char b[24];
    uint8_t level = power_source_get_level();
    snprintf(b, sizeof(b), "%u %%", (unsigned)level);
    update_cell(ROW_BATT_Y, b, level <= 20 ? COLOR_RED : COLOR_YELLOW,
                s_shown_batt, sizeof(s_shown_batt));
}

// Mostra o código necessário para ligar por BLE.
static bool show_passkey(uint32_t passkey) {
    char code[8];
    snprintf(code, sizeof(code), "%06lu", (unsigned long)passkey);
    clear_content();
    draw_string(4, CONTENT_Y0 + 4, "BLE PAIRING - PASSKEY:", COLOR_CYAN, 1);
    draw_string(26, CONTENT_Y0 + 20, code, COLOR_YELLOW, 3);     
    draw_string(4, CONTENT_Y0 + 50, "Introduza no telemovel", COLOR_WHITE, 1);
    return lcd_flush_rows(CONTENT_Y0, CONTENT_Y1);
}

// Atualiza o ecrã quando chegam medições ou mudam os estados.
static void display_task(void *arg) {
    QueueSetHandle_t input_set = (QueueSetHandle_t)arg;
    const uint32_t mask = SYS_STATUS_WIFI_UP | SYS_STATUS_SERVER_UP |
                          SYS_STATUS_BLE_ADV | SYS_STATUS_BLE_CONN |
                          SYS_STATUS_SD_ERROR | SYS_STATUS_SD_FULL;
    uint32_t shown_status = UINT32_MAX;
    uint32_t shown_pk = SYS_PASSKEY_NONE;
    sensor_sample_t last;
    bool have_last = false;

    fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, COLOR_BLACK);  
    draw_table();
    values_show(NULL);

    TickType_t next_refresh = xTaskGetTickCount() + pdMS_TO_TICKS(LCD_REFRESH_MS);

    for (;;) {
        uint32_t st = system_status_get() & mask;
        if (st != shown_status) {
            shown_status = st;
            const char *net = (st & SYS_STATUS_SERVER_UP) ? "SRV" : (st & SYS_STATUS_WIFI_UP) ? "WF" : "OFF";
            const char *ble = (st & SYS_STATUS_BLE_CONN) ? "CON" : (st & SYS_STATUS_BLE_ADV) ? "ADV" : "OFF";
            const char *sd  = (st & SYS_STATUS_SD_ERROR) ? "ERR" : (st & SYS_STATUS_SD_FULL) ? "FUL" : "OK";
            bool sd_bad = (st & (SYS_STATUS_SD_ERROR | SYS_STATUS_SD_FULL)) != 0;
            display_update_status(net, ble, sd, sd_bad);
        }

        uint32_t pk = system_status_get_passkey();
        if (pk != shown_pk) {
            if (pk != SYS_PASSKEY_NONE) {
                if (show_passkey(pk)) shown_pk = pk;
            } else {
                draw_table();                                   
                values_show(have_last ? &last : NULL);
                shown_pk = pk;
            }
        }
        if (shown_pk == SYS_PASSKEY_NONE){
            show_pending();                             
            show_battery();
        }
        int32_t left = (int32_t)(next_refresh - xTaskGetTickCount());
        QueueSetMemberHandle_t ready = xQueueSelectFromSet(input_set, left > 0 ? (TickType_t)left : 0);
        if ((int32_t)(xTaskGetTickCount() - next_refresh) >= 0) {
            lcd_refresh();
            next_refresh = xTaskGetTickCount() + pdMS_TO_TICKS(LCD_REFRESH_MS);
        }
        if (ready == s_sample_queue) {
            sensor_sample_t sample;
            if (xQueueReceive(s_sample_queue, &sample, 0) == pdTRUE) {
                last = sample;
                have_last = true;
                if (shown_pk == SYS_PASSKEY_NONE) values_show(&sample);
                backlight_wake();                        
            }
        } else if (ready == s_status_changed) {
            xSemaphoreTake(s_status_changed, 0);
        }
    }
}

// Prepara as filas e inicia a tarefa que atualiza o ecrã.
esp_err_t display_start(QueueHandle_t sample_queue) {
    if (sample_queue == NULL) return ESP_ERR_INVALID_ARG;
    s_sample_queue = sample_queue;
    s_status_changed = xSemaphoreCreateBinary();
    if (s_status_changed == NULL) return ESP_ERR_NO_MEM;

    QueueSetHandle_t input_set = xQueueCreateSet(uxQueueSpacesAvailable(sample_queue) + 1);
    if (input_set == NULL) return ESP_ERR_NO_MEM;
    if (xQueueAddToSet(sample_queue, input_set) != pdPASS ||
        xQueueAddToSet(s_status_changed, input_set) != pdPASS) {
        return ESP_FAIL;
    }
    esp_err_t err = system_status_add_listener_semaphore(s_status_changed);
    if (err != ESP_OK) return err;

    return (xTaskCreate(display_task, "display_task", 4096, input_set, 3, NULL) == pdPASS) ? ESP_OK : ESP_FAIL;
}