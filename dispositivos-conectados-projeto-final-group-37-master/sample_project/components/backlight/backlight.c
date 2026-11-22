#include "backlight.h"
#include "config.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdlib.h>

static const char *TAG = "BACKLIGHT";

#define BACKLIGHT_LEDC_MODE        LEDC_LOW_SPEED_MODE
#define BACKLIGHT_LEDC_TIMER       LEDC_TIMER_0
#define BACKLIGHT_LEDC_CHANNEL     LEDC_CHANNEL_0
#define BACKLIGHT_LEDC_RESOLUTION  LEDC_TIMER_13_BIT
#define BACKLIGHT_LEDC_FREQ_HZ     5000
#define BACKLIGHT_DUTY_MAX         ((1u << 13) - 1)

#define POT_ADC_ATTEN              ADC_ATTEN_DB_12
#define POT_ADC_BITWIDTH           ADC_BITWIDTH_12
#define POT_ADC_RAW_MAX            4095
#define POT_SAMPLES_PER_READ       4        

static adc_oneshot_unit_handle_t s_adc_unit = NULL;
static adc_channel_t s_adc_channel;
static adc_cali_handle_t s_adc_cali = NULL;   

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
    ledc_update_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL);
}

static void backlight_task(void *arg) {
    (void)arg;
    int last_applied_mv = -1;
    int filtered_mv = -1;                       

    for (;;) {
        backlight_config_t cfg;
        config_get_backlight(&cfg);           

        int mv = 0;
        if (read_pot_mv(cfg.pot_full_scale_mv, &mv) == ESP_OK) {
          
            filtered_mv = (filtered_mv < 0) ? mv : (filtered_mv * 3 + mv) / 4;

            if (last_applied_mv < 0 || abs(filtered_mv - last_applied_mv) >= (int)cfg.hysteresis_mv) {
                uint32_t duty = duty_from_mv(filtered_mv, &cfg);
                apply_duty(duty);
                last_applied_mv = filtered_mv;
                ESP_LOGI(TAG, "Pot %d mV -> duty %lu/%u", filtered_mv, (unsigned long)duty,
                         (unsigned)BACKLIGHT_DUTY_MAX);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(cfg.period_ms));
    }
}

esp_err_t backlight_init(int pot_gpio, int lit_gpio) {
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
        .clk_cfg = LEDC_AUTO_CLK,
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
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Backlight ready (pot GPIO %d, LIT GPIO %d)", pot_gpio, lit_gpio);
    }
    return err;
}

esp_err_t backlight_start_task(void) {
    return (xTaskCreate(backlight_task, "backlight_task", 3072, NULL, 2, NULL) == pdPASS) ? ESP_OK : ESP_FAIL;
}