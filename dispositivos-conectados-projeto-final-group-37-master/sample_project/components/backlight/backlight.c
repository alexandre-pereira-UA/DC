#include "backlight.h"
#include "config.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "driver/ledc.h"
#include "esp_pm.h"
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
#define BACKLIGHT_DUTY_TOP         ((BACKLIGHT_DUTY_MAX * 95u) / 100u)   /* brilho máximo: 95 % */

#define POT_ADC_ATTEN              ADC_ATTEN_DB_12
#define POT_ADC_BITWIDTH           ADC_BITWIDTH_12
#define POT_ADC_RAW_MAX            4095
#define POT_SAMPLES_PER_READ       4
#define POT_DEADBAND_MV            100     /* o ADC não chega a 0 nem ao fundo de escala: zona morta nas pontas */

static adc_oneshot_unit_handle_t s_adc_unit = NULL;
static adc_channel_t s_adc_channel;
static adc_cali_handle_t s_adc_cali = NULL;
static TaskHandle_t s_task = NULL;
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
    int lo = POT_DEADBAND_MV;
    int hi = (int)cfg->pot_full_scale_mv - POT_DEADBAND_MV;
    uint32_t duty_min = (BACKLIGHT_DUTY_MAX * cfg->min_duty_pct) / 100u;
    if (duty_min > BACKLIGHT_DUTY_TOP) duty_min = BACKLIGHT_DUTY_TOP;    /* o mínimo nunca passa o máximo */
    if (mv <= lo) return duty_min;                                       /* zona morta em baixo */
    if (mv >= hi) return BACKLIGHT_DUTY_TOP;                             /* zona morta em cima: 95 % */
    return duty_min + (uint32_t)(((uint64_t)(BACKLIGHT_DUTY_TOP - duty_min) * (uint32_t)(mv - lo))
                                 / (uint32_t)(hi - lo));
}

static void apply_duty(uint32_t duty) {
    ledc_set_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL, duty);
    ledc_update_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL);
}

/* RF6: brilho do TFT pelo potenciómetro, lido a cada period_ms. O ecrã está sempre aceso. */
static void backlight_task(void *arg) {
    (void)arg;
    int last_applied_mv = -1;
    int filtered_mv = -1;
    uint32_t duty = BACKLIGHT_DUTY_TOP;

    for (;;) {
        backlight_config_t cfg;
        config_get_backlight(&cfg);                 /* lido em cada ciclo: sem cópias locais */
        vTaskDelay(pdMS_TO_TICKS(cfg.period_ms));

        int mv = 0;
        if (read_pot_mv(cfg.pot_full_scale_mv, &mv) != ESP_OK) continue;
        filtered_mv = (filtered_mv < 0) ? mv : (filtered_mv * 3 + mv) / 4;   /* filtro contra ruído */
        if (last_applied_mv >= 0 && abs(filtered_mv - last_applied_mv) < (int)cfg.hysteresis_mv) continue;

        bool first = (last_applied_mv < 0);
        uint32_t new_duty = duty_from_mv(filtered_mv, &cfg);
        last_applied_mv = filtered_mv;
        if (first || new_duty != duty) {            /* só aplica e regista quando o brilho muda */
            duty = new_duty;
            apply_duty(duty);
            ESP_LOGI(TAG, "Pot %d mV -> duty %lu/%u", filtered_mv, (unsigned long)duty,
                     (unsigned)BACKLIGHT_DUTY_MAX);
        }
    }
}

esp_err_t backlight_init(int pot_gpio, int lit_gpio, int button_gpio) {
    (void)button_gpio;                              /* já não é usado: o ecrã não se apaga */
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
        .duty = BACKLIGHT_DUTY_TOP,
        .hpoint = 0,
    };
    err = ledc_channel_config(&channel_cfg);
    if (err != ESP_OK) return err;

    /* RF11: o PWM para no light sleep; como o ecrã está sempre aceso, o lock fica sempre ativo.
     * Sem CONFIG_PM_ENABLE não há lock (ESP_ERR_NOT_SUPPORTED) e tudo funciona como antes. */
    if (esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "backlight", &s_pm_lock) == ESP_OK) {
        esp_pm_lock_acquire(s_pm_lock);
    } else {
        s_pm_lock = NULL;
    }

    ESP_LOGI(TAG, "Backlight ready (pot GPIO %d, LIT GPIO %d)", pot_gpio, lit_gpio);
    return ESP_OK;
}

esp_err_t backlight_start_task(void) {
    return (xTaskCreate(backlight_task, "backlight_task", 3072, NULL, 2, &s_task) == pdPASS) ? ESP_OK : ESP_FAIL;
}