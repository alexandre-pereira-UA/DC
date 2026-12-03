#include "backlight.h"
#include "config.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "driver/ledc.h"
#include "driver/gpio.h"
#include "esp_pm.h"
#include "esp_sleep.h"
#include "system_status.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdlib.h>

static const char *TAG = "BACKLIGHT";

#define BACKLIGHT_LEDC_MODE        LEDC_LOW_SPEED_MODE
#define BACKLIGHT_LEDC_TIMER       LEDC_TIMER_0
#define BACKLIGHT_LEDC_CHANNEL     LEDC_CHANNEL_0
/* RF11: relógio XTAL (40 MHz), que não muda com o DFS; 5 kHz x 4096 = 20,48 MHz cabe nele */
#define BACKLIGHT_LEDC_RESOLUTION  LEDC_TIMER_12_BIT
#define BACKLIGHT_LEDC_FREQ_HZ     5000
#define BACKLIGHT_LEDC_CLK         LEDC_USE_XTAL_CLK
#define BACKLIGHT_DUTY_MAX         ((1u << 12) - 1)
#define BUTTON_RELEASE_POLL_MS     30

#define POT_ADC_ATTEN              ADC_ATTEN_DB_12
#define POT_ADC_BITWIDTH           ADC_BITWIDTH_12
#define POT_ADC_RAW_MAX            4095
#define POT_SAMPLES_PER_READ       4        

static adc_oneshot_unit_handle_t s_adc_unit = NULL;
static adc_channel_t s_adc_channel;
static adc_cali_handle_t s_adc_cali = NULL;   
static TaskHandle_t s_task = NULL;
static int s_button_gpio = -1;
static volatile bool s_button_pressed = false;
static esp_pm_lock_handle_t s_pm_lock = NULL;   /* ecrã aceso: o PWM não pode parar no light sleep */

static void calibration_init(adc_unit_t unit) {
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cali_cfg = {
        .unit_id = unit,
        .chan = s_adc_channel,
        .atten = POT_ADC_ATTEN,
        .bitwidth = POT_ADC_BITWIDTH,
    };
    if (adc_cali_create_scheme_curve_fitting(&cali_cfg, &s_adc_cali) == ESP_OK) {
        ESP_LOGI(TAG, "ADC calibration: curve fitting");
        return;
    }
#endif
    s_adc_cali = NULL;
    ESP_LOGW(TAG, "ADC calibration scheme unavailable: using basic linear calibration");
}

static esp_err_t read_pot_mv(uint32_t full_scale_mv, int *out_mv) {
    int raw_sum = 0;
    for (int n = 0; n < POT_SAMPLES_PER_READ; n++) {
        int raw = 0;
        esp_err_t err = adc_oneshot_read(s_adc_unit, s_adc_channel, &raw);
        if (err != ESP_OK) return err;
        raw_sum += raw;
    }
    int raw_avg = raw_sum / POT_SAMPLES_PER_READ;

    if (s_adc_cali != NULL) {
        return adc_cali_raw_to_voltage(s_adc_cali, raw_avg, out_mv);
    }
    *out_mv = (int)(((int64_t)raw_avg * full_scale_mv) / POT_ADC_RAW_MAX);
    return ESP_OK;
}

static uint32_t duty_from_mv(int mv, const backlight_config_t *cfg) {
    if (mv < 0) mv = 0;
    if ((uint32_t)mv > cfg->pot_full_scale_mv) mv = (int)cfg->pot_full_scale_mv;
    uint32_t duty_min = (BACKLIGHT_DUTY_MAX * cfg->min_duty_pct) / 100u;
    return duty_min + (uint32_t)(((uint64_t)(BACKLIGHT_DUTY_MAX - duty_min) * (uint32_t)mv)
                                 / cfg->pot_full_scale_mv);
}

static void apply_duty(uint32_t duty) {
    ledc_set_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL, duty);
    ledc_update_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL);   /* volta a ligar a saída após ledc_stop */
}

/* RF11: ecrã aceso = PWM a correr + PM lock (sem light sleep); apagado = LIT a 0 e o chip pode dormir */
static void screen_on(uint32_t duty) {
    if (s_pm_lock) esp_pm_lock_acquire(s_pm_lock);
    apply_duty(duty);
}

static void screen_off(void) {
    ledc_stop(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL, 0);
    if (s_pm_lock) esp_pm_lock_release(s_pm_lock);
}

/* Interrupção por nível (é a única que acorda do light sleep): desliga-se até o botão ser largado */
static void button_isr(void *arg) {
    (void)arg;
    gpio_intr_disable(s_button_gpio);
    s_button_pressed = true;
    BaseType_t higher = pdFALSE;
    if (s_task) vTaskNotifyGiveFromISR(s_task, &higher);
    portYIELD_FROM_ISR(higher);
}

static void rearm_button(void) {
    while (gpio_get_level(s_button_gpio) == 0) {
        vTaskDelay(pdMS_TO_TICKS(BUTTON_RELEASE_POLL_MS));
    }
    gpio_intr_enable(s_button_gpio);
}

static void backlight_task(void *arg) {
    (void)arg;
    int last_applied_mv = -1;
    int filtered_mv = -1;
    bool lit = true;                              /* aceso no arranque (cartão de visita) */
    uint32_t duty = BACKLIGHT_DUTY_MAX;
    TickType_t last_activity = xTaskGetTickCount();
    uint32_t prev_status = system_status_get();
    if (s_pm_lock) esp_pm_lock_acquire(s_pm_lock);
    /* acorda também com mudanças de estado (passkey, provisionamento, erro) mesmo com o ecrã apagado */
    if (system_status_add_listener(xTaskGetCurrentTaskHandle()) != ESP_OK) {
        ESP_LOGW(TAG, "No free status listener: only the button turns the screen on");
    }

    for (;;) {
        backlight_config_t cfg;
        config_get_backlight(&cfg);

        /* Aceso: lê o potenciómetro a cada period_ms. Apagado: dorme até haver motivo para acender */
        ulTaskNotifyTake(pdTRUE, lit ? pdMS_TO_TICKS(cfg.period_ms) : portMAX_DELAY);
        TickType_t now = xTaskGetTickCount();

        /* Motivos para acender / manter aceso */
        bool activity = false;
        if (s_button_pressed) {
            s_button_pressed = false;
            activity = true;
            rearm_button();
        }
        uint32_t status = system_status_get();
        bool passkey = system_status_get_passkey() != SYS_PASSKEY_NONE;   /* RF9': o PIN tem de se ver */
        uint32_t changed = status ^ prev_status;           /* bits que mudaram, nos dois sentidos */
        uint32_t rising = status & changed;
        prev_status = status;
        /* Acende quando um erro ou o provisionamento começa OU acaba (ver que voltou ao normal),
         * quando o telemóvel liga, ou enquanto houver PIN para mostrar */
        if (passkey ||
            (changed & (SYS_STATUS_PROVISIONING | SYS_STATUS_ANY_ERROR)) ||
            (rising & SYS_STATUS_BLE_CONN)) {
            activity = true;
        }
        if (activity) {
            last_activity = now;
            if (!lit) {
                screen_on(duty);
                lit = true;
                ESP_LOGI(TAG, "Screen on");
            }
        }
        if (!lit) continue;

        /* RF6: brilho pelo potenciómetro (rodá-lo também conta como atividade) */
        int mv = 0;
        if (read_pot_mv(cfg.pot_full_scale_mv, &mv) == ESP_OK) {
            filtered_mv = (filtered_mv < 0) ? mv : (filtered_mv * 3 + mv) / 4;
            if (last_applied_mv < 0 || abs(filtered_mv - last_applied_mv) >= (int)cfg.hysteresis_mv) {
                if (last_applied_mv >= 0) last_activity = now;
                duty = duty_from_mv(filtered_mv, &cfg);
                apply_duty(duty);
                last_applied_mv = filtered_mv;
                ESP_LOGI(TAG, "Pot %d mV -> duty %lu/%u", filtered_mv, (unsigned long)duty,
                         (unsigned)BACKLIGHT_DUTY_MAX);
            }
        }

        /* RF11: apaga depois de screen_timeout_s sem atividade (0 = sempre aceso) */
        if (cfg.screen_timeout_s > 0 && !passkey &&
            (now - last_activity) >= pdMS_TO_TICKS((uint32_t)cfg.screen_timeout_s * 1000u)) {
            screen_off();
            lit = false;
            ESP_LOGI(TAG, "Screen off after %u s without activity (BOOT button turns it on)",
                     (unsigned)cfg.screen_timeout_s);
        }
    }
}

static esp_err_t button_init(int button_gpio) {
    s_button_gpio = button_gpio;
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << button_gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_LOW_LEVEL,
    };
    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) return err;
    err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;   /* já instalado por outro módulo */
    err = gpio_isr_handler_add(button_gpio, button_isr, NULL);
    if (err != ESP_OK) return err;
    err = gpio_wakeup_enable(button_gpio, GPIO_INTR_LOW_LEVEL);         /* acorda o chip do light sleep */
    if (err == ESP_OK) err = esp_sleep_enable_gpio_wakeup();
    return err;
}

esp_err_t backlight_init(int pot_gpio, int lit_gpio, int button_gpio) {
    adc_unit_t unit;
    esp_err_t err = adc_oneshot_io_to_channel(pot_gpio, &unit, &s_adc_channel);
    if (err != ESP_OK) return err;

    adc_oneshot_unit_init_cfg_t unit_cfg = { .unit_id = unit, .ulp_mode = ADC_ULP_MODE_DISABLE };
    err = adc_oneshot_new_unit(&unit_cfg, &s_adc_unit);
    if (err != ESP_OK) return err;

    adc_oneshot_chan_cfg_t chan_cfg = { .atten = POT_ADC_ATTEN, .bitwidth = POT_ADC_BITWIDTH };
    err = adc_oneshot_config_channel(s_adc_unit, s_adc_channel, &chan_cfg);
    if (err != ESP_OK) return err;

    calibration_init(unit);

    ledc_timer_config_t timer_cfg = {
        .speed_mode = BACKLIGHT_LEDC_MODE,
        .timer_num = BACKLIGHT_LEDC_TIMER,
        .duty_resolution = BACKLIGHT_LEDC_RESOLUTION,
        .freq_hz = BACKLIGHT_LEDC_FREQ_HZ,
        .clk_cfg = BACKLIGHT_LEDC_CLK,
    };
    err = ledc_timer_config(&timer_cfg);
    if (err != ESP_OK) return err;

    ledc_channel_config_t channel_cfg = {
        .speed_mode = BACKLIGHT_LEDC_MODE,
        .channel = BACKLIGHT_LEDC_CHANNEL,
        .timer_sel = BACKLIGHT_LEDC_TIMER,
        .intr_type = LEDC_INTR_DISABLE,
        .gpio_num = lit_gpio,
        .duty = BACKLIGHT_DUTY_MAX,
        .hpoint = 0,
    };
    err = ledc_channel_config(&channel_cfg);
    if (err != ESP_OK) return err;

    /* Sem CONFIG_PM_ENABLE não há lock (ESP_ERR_NOT_SUPPORTED): o ecrã funciona como antes */
    if (esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "backlight", &s_pm_lock) != ESP_OK) s_pm_lock = NULL;

    if (button_gpio >= 0) {
        err = button_init(button_gpio);
        if (err != ESP_OK) ESP_LOGW(TAG, "Wake button unavailable: %s", esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "Backlight ready (pot GPIO %d, LIT GPIO %d, wake button GPIO %d)", pot_gpio, lit_gpio, button_gpio);
    return ESP_OK;
}

esp_err_t backlight_start_task(void) {
    return (xTaskCreate(backlight_task, "backlight_task", 3072, NULL, 2, &s_task) == pdPASS) ? ESP_OK : ESP_FAIL;
}
