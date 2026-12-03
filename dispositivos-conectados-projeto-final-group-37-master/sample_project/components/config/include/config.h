#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_event.h"

#define ECONODE_CONFIG_FILE_PATH "/sdcard/config.json"

esp_err_t config_init(SemaphoreHandle_t spi_mutex);

ESP_EVENT_DECLARE_BASE(CONFIG_EVENT);
enum {
    CONFIG_EVENT_CHANGED,   /* algum valor mudou (sensor, Wi-Fi, telemetria reagem) */
    CONFIG_EVENT_STATE,     /* só mudou o estado do ensaio de rede (confirmado): apenas eco */
};

/** Origem de uma alteração (aparece no eco e no audit.log). */
typedef enum {
    CONFIG_SRC_FILE = 0,
    CONFIG_SRC_BLE,
    CONFIG_SRC_TELEMETRY,
    CONFIG_SRC_ROLLBACK,
} config_source_t;

typedef struct {
    uint16_t period_ms;
    uint8_t  min_duty_pct;
    uint16_t hysteresis_mv;
    uint16_t pot_full_scale_mv;
    uint32_t screen_timeout_s;
    uint16_t screen_timeout_s;    /* RF11: apaga o ecrã sem atividade (0 = sempre aceso) */
} backlight_config_t;

void config_get_backlight(backlight_config_t *out);

/** RF19: fonte de alimentação ("usb" ou bateria virtual "simulated") */
typedef struct {
    bool     simulated;
    uint16_t capacity_mah;     /* bateria virtual */
    uint8_t  start_pct;
    uint16_t time_scale;       /* 1 s real = time_scale s simulados */
    float    base_ma;          /* corrente sempre presente (PPK2) */
    float    wifi_ma;          /* acréscimo com Wi-Fi ligado (PPK2) */
    float    ble_ma;           /* acréscimo com BLE ligado (PPK2) */
} power_config_t;

void config_get_power(power_config_t *out);

uint8_t   config_get_version(void);
uint16_t  config_get_node_id(void);
uint32_t  config_get_sampling_period(void);
esp_err_t config_get_telemetry_uri(char *dest, size_t max_len);
esp_err_t config_get_telemetry_topic(char *dest, size_t max_len);
esp_err_t config_get_ble_uuid_base(char *dest, size_t max_len);
esp_err_t config_get_wifi_ssid(char *dest, size_t max_len);
esp_err_t config_get_wifi_pass(char *dest, size_t max_len);
esp_err_t config_get_ntp_server(char *dest, size_t max_len);

/** RF15: identidade e chave PSK do DTLS (só para o transporte CoAP; nunca expostas por outra via). */
esp_err_t config_get_coap_psk(char *identity, size_t identity_len, char *key, size_t key_len);

bool      config_has_valid_wifi(void);
/** Rede completa: SSID + URI com esquema suportado (e PSK, se coaps://). */
bool      config_has_valid_network(void);

esp_err_t config_set_sampling_period(uint32_t period_sec);
esp_err_t config_set_wifi(const char *ssid, const char *pass);
esp_err_t config_save_to_sd(void);

/** @brief verdadeiro se o esquema do URI for suportado (mqtt://, ws://, coap://, coaps://). */
bool      config_uri_is_supported(const char *uri);

/**
 * @brief Configura a rede com uma única gravação atómica + um CONFIG_CHANGED (RF9/RF10).
 *        Uma alteração de rede inicia o ensaio de 60 s com reversão automática (RF7').
 * @return ESP_ERR_INVALID_ARG se um valor for inválido (nada é alterado)
 */
esp_err_t config_set_network(const char *ssid, const char *pass, const char *uri);

/**
 * @brief RF7': entrega um JSON de configuração recebido pelo canal de telemetria.
 *        Copia o texto e devolve logo; a validação, gravação e eco são feitos pela config_task.
 *        A mensagem é aplicada por inteiro ou rejeitada por inteiro.
 */
esp_err_t config_submit_json(const char *json, size_t len, config_source_t src);

/** @brief RF7': a telemetria chama isto quando liga ao servidor; confirma um ensaio de rede em curso. */
void      config_network_confirmed(void);

/**
 * @brief RF7': eco do estado corrente da configuração, em JSON, sem segredos (RNF6').
 * @return texto alocado (libertar com cJSON_free) ou NULL
 */
char     *config_build_echo(void);
