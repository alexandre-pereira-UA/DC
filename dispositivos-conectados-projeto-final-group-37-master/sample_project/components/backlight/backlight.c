#include "backlight.h"
#include "config.h"
#include "system_status.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "driver/ledc.h"
#include "driver/gpio.h"
#include "esp_sleep.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdlib.h>

static const char *TAG = "BACKLIGHT";

#define BACKLIGHT_LEDC_MODE        LEDC_LOW_SPEED_MODE
#define BACKLIGHT_LEDC_TIMER       LEDC_TIMER_0
#define BACKLIGHT_LEDC_CHANNEL     LEDC_CHANNEL_0
#define BACKLIGHT_LEDC_RESOLUTION  LEDC_TIMER_12_BIT
#define BACKLIGHT_LEDC_FREQ_HZ     5000
#define BACKLIGHT_LEDC_CLK         LEDC_USE_XTAL_CLK
#define BACKLIGHT_DUTY_MAX         ((1u << 12) - 1)
#define BACKLIGHT_DUTY_TOP         ((BACKLIGHT_DUTY_MAX * 95u) / 100u)   

#define POT_ADC_ATTEN              ADC_ATTEN_DB_12
#define POT_ADC_BITWIDTH           ADC_BITWIDTH_12
#define POT_ADC_RAW_MAX            4095
#define POT_SAMPLES_PER_READ       4
#define POT_DEADBAND_MV            100    
#define BACKLIGHT_IDLE_TIMEOUT_S   5      
#define BACKLIGHT_SAMPLE_SHOW_S    5      
#define BACKLIGHT_DIM_MIN_PERIOD_S 45      
#define BUTTON_RELEASE_POLL_MS     30
#define POT_ABSENT_MV              30     
#define POT_ABSENT_READS           3     

static adc_oneshot_unit_handle_t s_adc_unit = NULL;
static adc_channel_t s_adc_channel;
static adc_cali_handle_t s_adc_cali = NULL;
static TaskHandle_t s_task = NULL;
static int s_button_gpio = -1;
static volatile bool s_button_pressed = false;
static volatile bool s_sample_wake = false;

// Prepara a calibração usada para ler o potenciómetro.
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

// Lê várias vezes o potenciómetro e devolve a tensão média.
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

// Calcula o brilho mínimo definido na configuração.
static uint32_t duty_min_of(const backlight_config_t *cfg) {
    uint32_t duty_min = (BACKLIGHT_DUTY_MAX * cfg->min_duty_pct) / 100u;
    return (duty_min > BACKLIGHT_DUTY_TOP) ? BACKLIGHT_DUTY_TOP : duty_min;
}

// Converte a tensão do potenciómetro no nível de brilho.
static uint32_t duty_from_mv(int mv, const backlight_config_t *cfg) {
    int lo = POT_DEADBAND_MV;
    int hi = (int)cfg->pot_full_scale_mv - POT_DEADBAND_MV;
    uint32_t duty_min = duty_min_of(cfg);
    if (mv <= lo) return duty_min;                                       
    if (mv >= hi) return BACKLIGHT_DUTY_TOP;                            
    return duty_min + (uint32_t)(((uint64_t)(BACKLIGHT_DUTY_TOP - duty_min) * (uint32_t)(mv - lo))
                                 / (uint32_t)(hi - lo));
}

// Aplica o nível de brilho ao ecrã.
static void apply_duty(uint32_t duty) {
    ledc_set_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL, duty);
    ledc_update_duty(BACKLIGHT_LEDC_MODE, BACKLIGHT_LEDC_CHANNEL);
}

// Avisa a tarefa quando o botão é premido.
static void button_isr(void *arg) {
    (void)arg;
    gpio_intr_disable(s_button_gpio);
    s_button_pressed = true;
    BaseType_t higher = pdFALSE;
    if (s_task) vTaskNotifyGiveFromISR(s_task, &higher);
    portYIELD_FROM_ISR(higher);
}

// Espera que o botão seja largado antes de voltar a ativá-lo.
static void rearm_button(void) {
    while (gpio_get_level(s_button_gpio) == 0) {
        vTaskDelay(pdMS_TO_TICKS(BUTTON_RELEASE_POLL_MS));
    }
    gpio_intr_enable(s_button_gpio);
}

// Avisa a tarefa de que chegou uma nova medição para mostrar.
void backlight_wake(void) {
    s_sample_wake = true;
    if (s_task) xTaskNotifyGive(s_task);
}

// Mantém o brilho normal até ao tempo indicado.
static void hold_bright(TickType_t now, uint32_t secs, TickType_t *until) {
    TickType_t t = now + pdMS_TO_TICKS(secs * 1000u);
    if ((int32_t)(t - *until) > 0) *until = t;
}

// Ajusta o brilho com base no potenciómetro e na atividade do dispositivo.
static void backlight_task(void *arg) {
    (void)arg;
    int last_applied_mv = -1;
    int filtered_mv = -1;
    int last_good_mv = -1;      
    int low_reads = 0;        
    bool pot_absent = false;
    uint32_t duty = BACKLIGHT_DUTY_TOP;              
    bool dimmed = false;
    TickType_t bright_until = xTaskGetTickCount() + pdMS_TO_TICKS(BACKLIGHT_IDLE_TIMEOUT_S * 1000u);
    uint32_t prev_status = system_status_get();
    if (system_status_add_listener(xTaskGetCurrentTaskHandle()) != ESP_OK) {
        ESP_LOGW(TAG, "No free status listener: status changes do not restore the brightness");
    }

    for (;;) {
        backlight_config_t cfg;
        config_get_backlight(&cfg);                
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(cfg.period_ms));
        TickType_t now = xTaskGetTickCount();

        bool activity = false;
        if (s_button_pressed) {
            s_button_pressed = false;
            activity = true;
            rearm_button();
        }
        uint32_t status = system_status_get();
        bool passkey = system_status_get_passkey() != SYS_PASSKEY_NONE;   
        uint32_t changed = status ^ prev_status;
        uint32_t rising = status & changed;
        prev_status = status;
        if (passkey ||
            (changed & (SYS_STATUS_PROVISIONING | SYS_STATUS_ANY_ERROR |
                        SYS_STATUS_WIFI_UP)) ||                          
            (rising & (SYS_STATUS_BLE_CONN | SYS_STATUS_SERVER_UP))) {   
            activity = true;
        }
        int mv = 0;
        bool pot_ok = (read_pot_mv(cfg.pot_full_scale_mv, &mv) == ESP_OK);
        if (pot_ok) {
            if (!pot_absent && mv < POT_ABSENT_MV && last_good_mv > POT_DEADBAND_MV) {
                if (++low_reads >= POT_ABSENT_READS) {
                    pot_absent = true;
                    ESP_LOGW(TAG, "Potentiometer removed: keeping duty %lu/%u", (unsigned long)duty,
                             (unsigned)BACKLIGHT_DUTY_MAX);
                }
            } else if (pot_absent && mv > POT_DEADBAND_MV) {
                pot_absent = false;
                low_reads = 0;
                filtered_mv = mv;
                ESP_LOGI(TAG, "Potentiometer back");
            } else if (mv >= POT_ABSENT_MV) {
                low_reads = 0;                     
            }
            if (mv >= POT_ABSENT_MV) last_good_mv = mv;
        }
        if (pot_ok && !pot_absent && low_reads == 0) {
            filtered_mv = (filtered_mv < 0) ? mv : (filtered_mv * 3 + mv) / 4;   
            if (last_applied_mv < 0 || abs(filtered_mv - last_applied_mv) >= (int)cfg.hysteresis_mv) {
                bool first = (last_applied_mv < 0);
                uint32_t new_duty = duty_from_mv(filtered_mv, &cfg);
                last_applied_mv = filtered_mv;
                if (!first) activity = true;
                if (first || new_duty != duty) {       
                    duty = new_duty;
                    if (!dimmed) apply_duty(duty);
                    ESP_LOGI(TAG, "Pot %d mV -> duty %lu/%u", filtered_mv, (unsigned long)duty,
                             (unsigned)BACKLIGHT_DUTY_MAX);
                }
            }
        }

        if (activity) hold_bright(now, BACKLIGHT_IDLE_TIMEOUT_S, &bright_until);
        if (s_sample_wake) {                            
            s_sample_wake = false;
            hold_bright(now, BACKLIGHT_SAMPLE_SHOW_S, &bright_until);
        }

        bool dim_allowed = !passkey && config_get_sampling_period() >= BACKLIGHT_DIM_MIN_PERIOD_S;
        bool should_dim = dim_allowed && (int32_t)(now - bright_until) >= 0;
        if (should_dim && !dimmed) {
            apply_duty(duty_min_of(&cfg));
            dimmed = true;
            ESP_LOGI(TAG, "No interaction: screen dimmed to minimum");
        } else if (!should_dim && dimmed) {
            apply_duty(duty);
            dimmed = false;
            ESP_LOGI(TAG, "Screen brightness restored (duty %lu/%u)", (unsigned long)duty,
                     (unsigned)BACKLIGHT_DUTY_MAX);
        }
    }
}

// Prepara o botão para repor o brilho normal.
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
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;  
    err = gpio_isr_handler_add(button_gpio, button_isr, NULL);
    if (err != ESP_OK) return err;
    err = gpio_wakeup_enable(button_gpio, GPIO_INTR_LOW_LEVEL);      
    if (err == ESP_OK) err = esp_sleep_enable_gpio_wakeup();
    return err;
}

// Prepara o potenciómetro, o controlo do brilho e o botão.
esp_err_t backlight_init(int pot_gpio, int lit_gpio, int button_gpio) {
    adc_unit_t unit;
    esp_err_t err = adc_oneshot_io_to_channel(pot_gpio, &unit, &s_adc_channel);
    gpio_pulldown_en(pot_gpio);
    gpio_sleep_sel_dis(pot_gpio);           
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
        .gpio_num = lit_gpio,
        .duty = BACKLIGHT_DUTY_TOP,
        .hpoint = 0,
        .sleep_mode = LEDC_SLEEP_MODE_KEEP_ALIVE,   
    };
    err = ledc_channel_config(&channel_cfg);
    if (err != ESP_OK) return err;

    if (button_gpio >= 0) {
        err = button_init(button_gpio);
        if (err != ESP_OK) ESP_LOGW(TAG, "BOOT button unavailable: %s", esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "Backlight ready (pot GPIO %d, LIT GPIO %d, button GPIO %d)", pot_gpio, lit_gpio, button_gpio);
    return ESP_OK;
}

// Inicia a tarefa que controla o brilho do ecrã.
esp_err_t backlight_start_task(void) {
    return (xTaskCreate(backlight_task, "backlight_task", 3072, NULL, 2, &s_task) == pdPASS) ? ESP_OK : ESP_FAIL;
}