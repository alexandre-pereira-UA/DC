#include "seq_counter.h"
#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "SEQ";

#define SEQ_NVS_NAMESPACE  "econode"
#define SEQ_NVS_KEY        "seq_next"
#define SEQ_BLOCK_SIZE     64      /* one flash write per 64 samples */

static uint32_t s_next_seq = 0;
static uint32_t s_reserved_until = 0;

/* Persists the end of a new block before any number of it is used: after a reboot
 * numbering restarts at that end, so it never goes back (it may skip the unused rest). */
static esp_err_t reserve_block(void) {
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(SEQ_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    uint32_t new_end = s_next_seq + SEQ_BLOCK_SIZE;
    err = nvs_set_u32(nvs, SEQ_NVS_KEY, new_end);
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    if (err == ESP_OK) s_reserved_until = new_end;
    return err;
}

esp_err_t seq_counter_init(uint32_t *first_seq) {
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(SEQ_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    uint32_t stored = 0;
    err = nvs_get_u32(nvs, SEQ_NVS_KEY, &stored);
    nvs_close(nvs);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) return err;

    s_next_seq = stored;                         /* 0 on the very first boot */
    err = reserve_block();
    if (err == ESP_OK && first_seq) *first_seq = s_next_seq;
    ESP_LOGI(TAG, "Sequence resumes at %lu", (unsigned long)s_next_seq);
    return err;
}

uint32_t seq_counter_next(void) {
    if (s_next_seq >= s_reserved_until && reserve_block() != ESP_OK) {
        ESP_LOGE(TAG, "NVS reserve failed: numbering continues, persistence at risk");
    }
    return s_next_seq++;
}