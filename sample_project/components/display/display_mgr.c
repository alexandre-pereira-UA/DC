#include "display_mgr.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_adc/adc_oneshot.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include <string.h>
#include <stdio.h>
#include <ctype.h>

static const char *TAG = "DISPLAY";

#define PIN_MOSI        19
#define PIN_CLK         21
#define PIN_SD_CS       18  // Desativado para o SD não interferir
#define PIN_TFT_CS      22
#define PIN_DC          23
#define PIN_RST         11
#define PIN_LIT         10  // PWM Backlight
#define PIN_POT_ADC     ADC_CHANNEL_0 // GPIO 0

#define LCD_WIDTH       160
#define LCD_HEIGHT      80

// OFFSETS EXATOS PARA ADAFRUIT 160x80 REVISÃO B (PAISAGEM)
#define COL_OFFSET      1
#define ROW_OFFSET      26

// PWM LEDC
#define LEDC_TIMER              LEDC_TIMER_0
#define LEDC_MODE               LEDC_LOW_SPEED_MODE
#define LEDC_CHANNEL            LEDC_CHANNEL_0
#define LEDC_DUTY_RES           LEDC_TIMER_10_BIT

static spi_device_handle_t s_spi_dev = NULL;
static adc_oneshot_unit_handle_t s_adc_handle = NULL;
static uint16_t s_framebuffer[LCD_WIDTH * LCD_HEIGHT];

// Fonte 5x7 ASCII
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

static void lcd_cmd(uint8_t cmd) {
    gpio_set_level(PIN_DC, 0);
    spi_transaction_t t = {
        .length = 8,
        .tx_buffer = &cmd,
    };
    spi_device_polling_transmit(s_spi_dev, &t);
}

static void lcd_data(const uint8_t *data, int len) {
    if (len <= 0) return;
    gpio_set_level(PIN_DC, 1);
    spi_transaction_t t = {
        .length = len * 8,
        .tx_buffer = data,
    };
    spi_device_polling_transmit(s_spi_dev, &t);
}

static void lcd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    uint8_t caset[4] = {0, (uint8_t)(x0 + COL_OFFSET), 0, (uint8_t)(x1 + COL_OFFSET)};
    uint8_t raset[4] = {0, (uint8_t)(y0 + ROW_OFFSET), 0, (uint8_t)(y1 + ROW_OFFSET)};
    lcd_cmd(0x2A); lcd_data(caset, 4);
    lcd_cmd(0x2B); lcd_data(raset, 4);
    lcd_cmd(0x2C);
}

static void lcd_flush(void) {
    lcd_set_window(0, 0, LCD_WIDTH - 1, LCD_HEIGHT - 1);
    gpio_set_level(PIN_DC, 1);
    spi_transaction_t t = {
        .length = LCD_WIDTH * LCD_HEIGHT * 16,
        .tx_buffer = s_framebuffer,
    };
    spi_device_polling_transmit(s_spi_dev, &t);
}

static void draw_pixel(int x, int y, uint16_t color) {
    if (x < 0 || x >= LCD_WIDTH || y < 0 || y >= LCD_HEIGHT) return;
    s_framebuffer[y * LCD_WIDTH + x] = (color >> 8) | (color << 8);
}

static void fill_rect(int x, int y, int w, int h, uint16_t color) {
    for (int j = y; j < y + h; j++) {
        for (int i = x; i < x + w; i++) {
            draw_pixel(i, j, color);
        }
    }
}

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

static void draw_string(int x, int y, const char *str, uint16_t color, uint8_t scale) {
    while (*str) {
        draw_char(x, y, *str, color, scale);
        x += (6 * scale);
        str++;
    }
}

// Tarefa que lê o potenciómetro e atualiza o brilho de forma contínua
static void backlight_pot_task(void *pvParameters) {
    int adc_raw = 0;
    while (1) {
        if (s_adc_handle) {
            if (adc_oneshot_read(s_adc_handle, PIN_POT_ADC, &adc_raw) == ESP_OK) {
                uint32_t duty = (adc_raw * 1023) / 4095;
                if (duty < 30) duty = 0;
                ledc_set_duty(LEDC_MODE, LEDC_CHANNEL, duty);
                ledc_update_duty(LEDC_MODE, LEDC_CHANNEL);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

esp_err_t display_init(void) {
    // 1. Manter o SD desselecionado para não colidir no SPI
    gpio_config_t sd_cs_conf = {
        .pin_bit_mask = (1ULL << PIN_SD_CS),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&sd_cs_conf);
    gpio_set_level(PIN_SD_CS, 1);

    // 2. Configurar DC e RST
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << PIN_DC) | (1ULL << PIN_RST),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&io_conf);

    // 3. Reset de hardware
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    // 4. SPI a 8 MHz (estável para fios de breadboard)
    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 8 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = PIN_TFT_CS,
        .queue_size = 7,
    };
    esp_err_t ret = spi_bus_add_device(SPI2_HOST, &devcfg, &s_spi_dev);
    if (ret != ESP_OK) return ret;

    // 5. Inicialização ST7735 Adafruit
    lcd_cmd(0x01); vTaskDelay(pdMS_TO_TICKS(150)); // SW Reset
    lcd_cmd(0x11); vTaskDelay(pdMS_TO_TICKS(200)); // Sleep Out
    
    uint8_t colmod = 0x05; // 16-bit RGB565
    lcd_cmd(0x3A); lcd_data(&colmod, 1);

    // Rotação Paisagem para Adafruit 160x80 (MADCTL_MY | MADCTL_MV | MADCTL_BGR)
    uint8_t madctl = 0xA8;
    lcd_cmd(0x36); lcd_data(&madctl, 1);

    lcd_cmd(0x21); // Inversão ativa (cores originais)
    lcd_cmd(0x29); vTaskDelay(pdMS_TO_TICKS(100)); // Display ON

    // LimparFramebuffer a preto
    fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, COLOR_BLACK);
    lcd_flush();

    // 6. Configurar PWM para o Backlight (arranca a 0 para não piscar no boot)
    ledc_timer_config_t ledc_timer = {
        .speed_mode = LEDC_MODE,
        .timer_num = LEDC_TIMER,
        .duty_resolution = LEDC_DUTY_RES,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK
    };
    ledc_timer_config(&ledc_timer);

    ledc_channel_config_t ledc_channel = {
        .speed_mode = LEDC_MODE,
        .channel = LEDC_CHANNEL,
        .timer_sel = LEDC_TIMER,
        .intr_type = LEDC_INTR_DISABLE,
        .gpio_num = PIN_LIT,
        .duty = 0, // Desligado inicialmente
        .hpoint = 0
    };
    ledc_channel_config(&ledc_channel);

    // 7. Configurar ADC1 para o Potenciómetro
    adc_oneshot_unit_init_cfg_t init_config1 = {
        .unit_id = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    adc_oneshot_new_unit(&init_config1, &s_adc_handle);

    adc_oneshot_chan_cfg_t chan_config = {
        .bitwidth = ADC_BITWIDTH_12,
        .atten = ADC_ATTEN_DB_12,
    };
    adc_oneshot_config_channel(s_adc_handle, PIN_POT_ADC, &chan_config);

    // Iniciar leitura do potenciómetro
    xTaskCreate(backlight_pot_task, "pot_task", 2048, NULL, 4, NULL);

    ESP_LOGI(TAG, "Display subsystem ready.");
    return ESP_OK;
}

void display_update_status(const char *net_status, const char *ble_status) {
    fill_rect(0, 0, LCD_WIDTH, 14, 0x0010);
    char bar[32];
    snprintf(bar, sizeof(bar), "WIFI:%-4s BLE:%-4s", net_status, ble_status);
    draw_string(4, 3, bar, COLOR_CYAN, 1);
    fill_rect(0, 14, LCD_WIDTH, 1, COLOR_WHITE);
    lcd_flush();
}

void display_update_sensor_data(float temp, float hum) {
    fill_rect(0, 16, LCD_WIDTH, 64, COLOR_BLACK);
    char buf[24];
    snprintf(buf, sizeof(buf), "T: %.1f C", temp);
    draw_string(8, 22, buf, COLOR_RED, 2);

    snprintf(buf, sizeof(buf), "H: %.1f %%", hum);
    draw_string(8, 48, buf, COLOR_GREEN, 2);
    lcd_flush();
}

void display_show_boot_screen(uint16_t node_id) {
    fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, COLOR_BLACK);
    draw_string(14, 15, "ECONODE v1.0", COLOR_GREEN, 2);
    char id_str[24];
    snprintf(id_str, sizeof(id_str), "NODE ID: %u", node_id);
    draw_string(24, 45, id_str, COLOR_YELLOW, 1);
    draw_string(18, 62, "INITIALIZING...", COLOR_WHITE, 1);
    lcd_flush();
}