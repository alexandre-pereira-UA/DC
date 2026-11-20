#include "timesync.h"
#include "config.h"
#include "oplog.h"
#include "system_status.h"
#include "esp_netif_sntp.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <stdio.h>
#include <sys/time.h>

static const char *TAG = "TIMESYNC";

static char s_ntp_server[64];          /* SNTP keeps a pointer: must stay valid */
static volatile bool s_synced = false;
static bool s_started = false;

static int64_t now_utc_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

/* Called by the SNTP client on every successful synchronisation (first one and periodic re-syncs) */
static void on_time_synced(struct timeval *tv) {
    (void)tv;
    s_synced = true;
    system_status_set(SYS_STATUS_TIME_SYNCED);

    /* The uptime <-> UTC pair lets readings taken before this point be dated afterwards (RF4') */
    char msg[64];
    snprintf(msg, sizeof(msg), "SNTP sync uptime=%lld utc=%lld",
             (long long)(esp_timer_get_time() / 1000), (long long)now_utc_ms());
    ESP_LOGI(TAG, "%s", msg);
    oplog_log(OPLOG_LEVEL_INFO, OPLOG_TIME_SYNCED, msg);
}

static void on_got_ip(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg; (void)base; (void)id; (void)data;
    if (s_started) return;                       /* lwIP SNTP keeps re-syncing by itself */

    config_get_ntp_server(s_ntp_server, sizeof(s_ntp_server));
    esp_sntp_config_t sntp_cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(s_ntp_server);
    sntp_cfg.sync_cb = on_time_synced;
    if (esp_netif_sntp_init(&sntp_cfg) == ESP_OK) {
        s_started = true;
        ESP_LOGI(TAG, "SNTP started (server %s)", s_ntp_server);
    }
}

esp_err_t timesync_init(void) {
    return esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip, NULL);
}

bool timesync_get_utc_ms(int64_t *utc_ms) {
    if (!s_synced || utc_ms == NULL) return false;
    *utc_ms = now_utc_ms();
    return true;
}