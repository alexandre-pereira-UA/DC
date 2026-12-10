#include "power_source.h"
#include "config.h"
#include "system_status.h"
#include "oplog.h"

#include "esp_event.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include <stdbool.h>
#include <stdio.h>

static const char *TAG = "POWER";

#define LOW_LEVEL_PCT   20

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static power_config_t s_cfg;
static double s_remaining_mah = 0;
static int64_t s_last_us = 0;
static bool s_low_logged = false;
static bool s_empty_logged = false;

// Reinicia a carga da bateria simulada e os avisos de nível.
static void reset_battery_locked(void) {
    s_remaining_mah = (double)s_cfg.capacity_mah * s_cfg.start_pct / 100.0;
    s_last_us = esp_timer_get_time();
    s_low_logged = s_empty_logged = false;
}

// Regista o modo de alimentação e as definições da bateria.
static void log_mode(void) {
    char msg[80];
    if (s_cfg.simulated) {
        snprintf(msg, sizeof(msg), "Power: simulated battery %u mAh, start %u %%, x%u",
                 s_cfg.capacity_mah, s_cfg.start_pct, s_cfg.time_scale);
        if (s_cfg.base_ma <= 0 && s_cfg.wifi_ma <= 0 && s_cfg.ble_ma <= 0) {
            ESP_LOGW(TAG, "Simulated battery without currents in config: it will not discharge");
        }
    } else {
        snprintf(msg, sizeof(msg), "Power: USB (no battery), level reported as 100 %%");
    }
    ESP_LOGI(TAG, "%s", msg);
    oplog_log(OPLOG_LEVEL_INFO, OPLOG_POWER_MODE, msg);
}

// Atualiza as definições e reinicia a carga se o modo mudou.
static void on_config_changed(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg; (void)base; (void)id; (void)data;
    power_config_t next;
    config_get_power(&next);

    taskENTER_CRITICAL(&s_lock);
    bool restart = next.simulated != s_cfg.simulated || next.capacity_mah != s_cfg.capacity_mah ||
                   next.start_pct != s_cfg.start_pct || next.time_scale != s_cfg.time_scale;
    bool currents = next.base_ma != s_cfg.base_ma || next.wifi_ma != s_cfg.wifi_ma ||
                    next.ble_ma != s_cfg.ble_ma;
    s_cfg = next;
    if (restart) reset_battery_locked();
    taskEXIT_CRITICAL(&s_lock);

    if (restart || currents) log_mode();
}

// Carrega as definições de energia e escuta futuras alterações.
esp_err_t power_source_init(void) {
    config_get_power(&s_cfg);
    taskENTER_CRITICAL(&s_lock);
    reset_battery_locked();
    taskEXIT_CRITICAL(&s_lock);
    log_mode();
    return esp_event_handler_register(CONFIG_EVENT, CONFIG_EVENT_CHANGED, on_config_changed, NULL);
}

// Devolve o nível da bateria ou da alimentação USB.
uint8_t power_source_get_level(void) {
    bool log_low = false, log_empty = false;
    uint8_t level = 100;

    taskENTER_CRITICAL(&s_lock);
    if (s_cfg.simulated && s_cfg.capacity_mah > 0) {
        /* Corrente do estado atual, aplicada ao tempo desde a última leitura (lida a cada amostra) */
        int64_t now = esp_timer_get_time();
        double hours = (double)(now - s_last_us) / 3.6e9 * s_cfg.time_scale;
        s_last_us = now;

        uint32_t bits = system_status_get();
        double ma = s_cfg.base_ma;
        if (bits & SYS_STATUS_WIFI_UP)  ma += s_cfg.wifi_ma;
        if (bits & SYS_STATUS_BLE_CONN) ma += s_cfg.ble_ma;

        s_remaining_mah -= ma * hours;
        if (s_remaining_mah < 0) s_remaining_mah = 0;
        level = (uint8_t)(s_remaining_mah * 100.0 / s_cfg.capacity_mah + 0.5);
        if (level > 100) level = 100;

        if (level <= LOW_LEVEL_PCT && !s_low_logged) { s_low_logged = true; log_low = true; }
        if (level == 0 && !s_empty_logged)            { s_empty_logged = true; log_empty = true; }
    }
    taskEXIT_CRITICAL(&s_lock);

    /* fora da secção crítica: o oplog escreve no cartão */
    if (log_low)   oplog_log(OPLOG_LEVEL_WARN, OPLOG_POWER_LOW, "Simulated battery low (<= 20 %)");
    if (log_empty) oplog_log(OPLOG_LEVEL_ERROR, OPLOG_POWER_EMPTY, "Simulated battery empty");
    return level;
}

// Devolve o nome da fonte de energia atual.
const char *power_source_name(void) {
    return s_cfg.simulated ? "simulated" : "usb";
}
