#include "status_led.h"
#include "led_strip.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "system_status.h"

static const char *TAG = "STATUS_LED";

#define PROV_BLINK_MS      500
#define SELFTEST_STEP_MS   400
#define TX_PULSE_MIN_MS    300   
#define LED_BRIGHTNESS_PCT  25      /*Luz do LED está a 25%*/
#define DIM(v)              ((v) * LED_BRIGHTNESS_PCT / 100)

typedef enum {
    LED_STATE_NORMAL,
    LED_STATE_ERROR,
    LED_STATE_TRANSMISSION,
    LED_STATE_PROVISIONING
} led_state_t;

static led_strip_handle_t s_led_strip = NULL;

// Mostra no LED a cor correspondente ao estado.
static void led_show(led_state_t state) {
    if (!s_led_strip) return;
    switch (state) {
        case LED_STATE_NORMAL:       led_strip_set_pixel(s_led_strip, DIM(0), DIM(0), DIM(35), DIM(0));  break; // Sporting //
        case LED_STATE_ERROR:        led_strip_set_pixel(s_led_strip, DIM(0), DIM(40), DIM(0), DIM(0));  break; // Vermelho //
        case LED_STATE_TRANSMISSION: led_strip_set_pixel(s_led_strip, DIM(0), DIM(35), DIM(30), DIM(0)); break; // Amarelo //
        case LED_STATE_PROVISIONING: led_strip_set_pixel(s_led_strip, DIM(0), DIM(0), DIM(0), DIM(45));  break; // Azul   //
    }
    led_strip_refresh(s_led_strip);
}

// Prepara o LED RGB e mostra o estado normal.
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
        led_show(LED_STATE_NORMAL);
    }
    return err;
}

// Mostra cada cor do LED para verificar que funciona.
void status_led_selftest(void) {
    static const led_state_t sequence[] = {
        LED_STATE_NORMAL, LED_STATE_TRANSMISSION, LED_STATE_PROVISIONING, LED_STATE_ERROR
    };
    static const char *names[] = {"green", "yellow", "blue", "red"};
    for (size_t i = 0; i < sizeof(sequence) / sizeof(sequence[0]); i++) {
        ESP_LOGI(TAG, "Self-test: %s", names[i]);
        led_show(sequence[i]);
        vTaskDelay(pdMS_TO_TICKS(SELFTEST_STEP_MS));
    }
    led_show(LED_STATE_NORMAL);
}

// Escolhe o estado do LED a partir dos avisos do sistema.
static led_state_t state_from_bits(uint32_t bits) {
    if (bits & SYS_STATUS_ANY_ERROR)    return LED_STATE_ERROR;
    if (bits & SYS_STATUS_TX_ACTIVE)    return LED_STATE_TRANSMISSION;
    return LED_STATE_NORMAL;
}

// Atualiza o LED quando muda o estado do sistema.
static void led_task(void *arg) {
    (void)arg;
    ESP_ERROR_CHECK(system_status_add_listener(xTaskGetCurrentTaskHandle()));

    int shown_state = -1;
    bool tx_pulse_active = false;
    TickType_t tx_pulse_end = 0;
    bool provisioning = false;
    bool blink_blue = false;
    TickType_t blink_next = 0;

    for (;;) {
        TickType_t wait_ticks = portMAX_DELAY;
        if (tx_pulse_active) {
            int32_t remaining = (int32_t)(tx_pulse_end - xTaskGetTickCount());

            if (remaining > 0) wait_ticks = (TickType_t)remaining;
        }
        if (provisioning) {                      
            int32_t to_blink = (int32_t)(blink_next - xTaskGetTickCount());
            TickType_t t = (to_blink > 0) ? (TickType_t)to_blink : 0;
            if (t < wait_ticks) wait_ticks = t;
        }
        ulTaskNotifyTake(pdTRUE, wait_ticks);

        uint32_t bits = system_status_get();

        if (system_status_take_latched(SYS_STATUS_TX_ACTIVE)) {
            tx_pulse_active = true;
            tx_pulse_end = xTaskGetTickCount() + pdMS_TO_TICKS(TX_PULSE_MIN_MS);
        }
        if (tx_pulse_active &&
            (int32_t)(xTaskGetTickCount() - tx_pulse_end) >= 0 &&
            !(bits & SYS_STATUS_TX_ACTIVE)) {
            tx_pulse_active = false;           
        }
        if (tx_pulse_active) {
            bits |= SYS_STATUS_TX_ACTIVE;
        }

        provisioning = (bits & SYS_STATUS_PROVISIONING) != 0;
        led_state_t state = state_from_bits(provisioning ? (bits & ~SYS_STATUS_TX_ACTIVE) : bits);
        if (provisioning) {
            TickType_t now = xTaskGetTickCount();
            if ((int32_t)(now - blink_next) >= 0) {
                blink_blue = !blink_blue;
                blink_next = now + pdMS_TO_TICKS(PROV_BLINK_MS);
            }
        if (blink_blue) state = LED_STATE_PROVISIONING;
        } else {
            blink_blue = false;
        }
        if ((int)state != shown_state) {
            led_show(state);
            shown_state = (int)state;
        }
    }
}

// Inicia a tarefa que controla o LED.
esp_err_t status_led_start_task(void) {
    return (xTaskCreate(led_task, "status_led_task", 3072, NULL, 2, NULL) == pdPASS) ? ESP_OK : ESP_FAIL;
}