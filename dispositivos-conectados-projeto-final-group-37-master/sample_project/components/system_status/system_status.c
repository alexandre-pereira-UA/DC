#include "system_status.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

static EventGroupHandle_t s_group = NULL;

esp_err_t system_status_init(void) {
    if (s_group == NULL) {
        s_group = xEventGroupCreate();
    }
    return (s_group != NULL) ? ESP_OK : ESP_ERR_NO_MEM;
}

void system_status_set(uint32_t bits)   { if (s_group) xEventGroupSetBits(s_group, bits); }
void system_status_clear(uint32_t bits) { if (s_group) xEventGroupClearBits(s_group, bits); }
uint32_t system_status_get(void)        { return s_group ? (uint32_t)xEventGroupGetBits(s_group) : 0; }
