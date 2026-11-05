#include "storage.h"
#include "esp_log.h"
#include "stdio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "driver/spi_master.h"
#include "driver/sdspi_host.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
static const char *TAG = "STORAGE";
static SemaphoreHandle_t s_lock;
static bool s_available;
static sdmmc_card_t *s_card;
esp_err_t storage_init(int cs_pin)
{
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) return ESP_ERR_NO_MEM;
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = cs_pin; slot.host_id = host.slot;
    esp_vfs_fat_sdmmc_mount_config_t mount = { .format_if_mount_failed = false, .max_files = 4, .allocation_unit_size = 16 * 1024 };
    esp_err_t err = esp_vfs_fat_sdspi_mount("/sdcard", &host, &slot, &mount, &s_card);
    if (err != ESP_OK) { ESP_LOGW(TAG, "microSD unavailable (%s); continuing without storage", esp_err_to_name(err)); return err; }
    s_available = true;
    FILE *f = fopen("/sdcard/telemetry.csv", "r");
    if (f == NULL) {
        f = fopen("/sdcard/telemetry.csv", "w");
        if (f != NULL) {
            fputs("format_version,timestamp_ms,counter,temperature_c,humidity_pct\n", f);
            fclose(f);
        }
    } else {
        fclose(f);
    }
    return ESP_OK;
}
bool storage_is_available(void) { return s_available; }
esp_err_t storage_append_sample(const sensor_sample_t *sample)
{
    if (!sample) return ESP_ERR_INVALID_ARG;
    if (sample->format_version != SENSOR_DATA_FORMAT_VERSION) return ESP_ERR_INVALID_VERSION;
    if (!s_available) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    FILE *f = fopen("/sdcard/telemetry.csv", "a");
    if (!f) { xSemaphoreGive(s_lock); return ESP_FAIL; }
    int n = fprintf(f, "%u,%lld,%lu,%.3f,%.3f\n", sample->format_version,
                    (long long)sample->timestamp_ms, (unsigned long)sample->counter,
                    sample->temperature, sample->humidity);
    fclose(f); xSemaphoreGive(s_lock);
    return n > 0 ? ESP_OK : ESP_FAIL;
}
