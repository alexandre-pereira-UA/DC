#include "status_led.h"
#include "led_strip.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "system_status.h"

static const char *TAG = "LED_STATUS";
static led_strip_handle_t s_led_strip = NULL;

#define SELFTEST_STEP_MS 400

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
        .resolution_hz = 10 * 1000 * 1000,
        .flags.with_dma = false,
    };
    esp_err_t err = led_strip_new_rmt_device(&strip_config, &rmt_config, &s_led_strip);
    if (err == ESP_OK) {
        led_strip_clear(s_led_strip);
        status_led_set_state(LED_STATE_NORMAL);
    }
    return err;
}

void status_led_set_state(led_system_state_t state) {
    if (!s_led_strip) return;

    switch (state) {
        case LED_STATE_NORMAL:       led_strip_set_pixel(s_led_strip, 0, 0, 35, 0);  break;  /* Verde Sporting  */
        case LED_STATE_ERROR:        led_strip_set_pixel(s_led_strip, 0, 40, 0, 0);  break;  /* Vermelho Benfica    */
        case LED_STATE_TRANSMISSION: led_strip_set_pixel(s_led_strip, 0, 35, 30, 0); break;  /* Amarelo Beira-Mar */
        case LED_STATE_PROVISIONING: led_strip_set_pixel(s_led_strip, 0, 0, 0, 45);  break;  /* Azul Porto   */
    }
    led_strip_refresh(s_led_strip);
}

void status_led_selftest(void) {
    static const led_system_state_t seq[] = {
        LED_STATE_NORMAL, LED_STATE_TRANSMISSION, LED_STATE_PROVISIONING, LED_STATE_ERROR
    };
    static const char *names[] = {"green", "yellow", "blue", "red"};
    for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
        ESP_LOGI(TAG, "Self-test: %s", names[i]);
        status_led_set_state(seq[i]);
        vTaskDelay(pdMS_TO_TICKS(SELFTEST_STEP_MS));
    }
    status_led_set_state(LED_STATE_NORMAL);
}

static led_system_state_t state_from_bits(uint32_t bits) {
    if (bits & SYS_STATUS_PROVISIONING) return LED_STATE_PROVISIONING;
    if (bits & SYS_STATUS_ANY_ERROR)    return LED_STATE_ERROR;
    if (bits & SYS_STATUS_TX_ACTIVE)    return LED_STATE_TRANSMISSION;
    return LED_STATE_NORMAL;
}

static void led_task(void *arg) {
    int last = -1;
    for (;;) {
        led_system_state_t st = state_from_bits(system_status_get());
        if ((int)st != last) {
            status_led_set_state(st);
            last = (int)st;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

esp_err_t status_led_start_task(void) {
    return (xTaskCreate(led_task, "status_led_task", 3072, NULL, 2, NULL) == pdPASS) ? ESP_OK : ESP_FAIL;
}

static void demo_button_task(void *arg) {
    int pin = (int)(intptr_t)arg;
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << pin,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&cfg);

    int step = 0;
    bool was_pressed = false;
    for (;;) {
        bool pressed = (gpio_get_level(pin) == 0);
        if (pressed && !was_pressed) {
            step = (step + 1) % 3;
            system_status_clear(SYS_STATUS_TX_ACTIVE | SYS_STATUS_PROVISIONING);
            if (step == 1) system_status_set(SYS_STATUS_TX_ACTIVE);
            if (step == 2) system_status_set(SYS_STATUS_PROVISIONING);
            ESP_LOGI(TAG, "Demo button: step %d (0=off, 1=yellow, 2=blue)", step);
        }
        was_pressed = pressed;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

esp_err_t status_led_demo_button_start(int gpio_num) {
    return (xTaskCreate(demo_button_task, "led_demo_btn", 2048, (void *)(intptr_t)gpio_num, 1, NULL) == pdPASS) ? ESP_OK : ESP_FAIL;
}
