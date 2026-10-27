#include "status_led.h"
#include "led_strip.h"
#include "esp_log.h"

static const char *TAG = "LED_STATUS";
static led_strip_handle_t s_led_strip = NULL;

esp_err_t status_led_init(int gpio_num) {
    led_strip_config_t strip_config = {
        .strip_gpio_num = gpio_num,
        .max_leds = 1,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        .flags.invert_out = false,
    };
    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000, // 10MHz
        .flags.with_dma = false,
    };
    esp_err_t err = led_strip_new_rmt_device(&strip_config, &rmt_config, &s_led_strip);
    if (err == ESP_OK) {
        led_strip_clear(s_led_strip);
        status_led_set_state(LED_STATE_NORMAL); // Inicia a Verde
    }
    return err;
}

void status_led_set_state(led_system_state_t state) {
    if (!s_led_strip) return;

    switch (state) {
        case LED_STATE_NORMAL:
            // Verde (R=0, G=30, B=0) - brilho moderado para não encandear
            led_strip_set_pixel(s_led_strip, 0, 0, 35, 0);
            break;
        case LED_STATE_ERROR:
            // Vermelho
            led_strip_set_pixel(s_led_strip, 0, 40, 0, 0);
            break;
        case LED_STATE_TRANSMISSION:
            // Amarelo (Vermelho + Verde)
            led_strip_set_pixel(s_led_strip, 0, 35, 30, 0);
            break;
        case LED_STATE_PROVISIONING:
            // Azul
            led_strip_set_pixel(s_led_strip, 0, 0, 0, 45);
            break;
    }
    led_strip_refresh(s_led_strip);
}