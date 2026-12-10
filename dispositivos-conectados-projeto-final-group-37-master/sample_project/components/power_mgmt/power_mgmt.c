#include "power_mgmt.h"
#include "oplog.h"
#include "esp_pm.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "POWER_MGMT";

#define MIN_CPU_FREQ_MHZ   40

// Ativa as opções de poupança de energia do processador.
esp_err_t power_mgmt_init(void) {
#if CONFIG_PM_ENABLE
    esp_pm_config_t pm = {
        .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz = MIN_CPU_FREQ_MHZ,
#if CONFIG_FREERTOS_USE_TICKLESS_IDLE
        .light_sleep_enable = true,
#else
        .light_sleep_enable = false,
#endif
    };
    esp_err_t err = esp_pm_configure(&pm);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_pm_configure failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "Power management: DFS %d-%d MHz, automatic light sleep %s",
             MIN_CPU_FREQ_MHZ, CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, pm.light_sleep_enable ? "ON" : "OFF");
    oplog_log(OPLOG_LEVEL_INFO, OPLOG_POWER_MGMT,
              pm.light_sleep_enable ? "Power management: DFS + light sleep" : "Power management: DFS only");
    return ESP_OK;
#else
    ESP_LOGW(TAG, "CONFIG_PM_ENABLE is off: no power management");
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
