#pragma once
#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"


#define SYS_STATUS_WIFI_UP        (1u << 0)
#define SYS_STATUS_SERVER_UP      (1u << 1)
#define SYS_STATUS_BLE_ADV        (1u << 2)
#define SYS_STATUS_BLE_CONN       (1u << 3)
#define SYS_STATUS_PROVISIONING   (1u << 4)
#define SYS_STATUS_TX_ACTIVE      (1u << 5)
#define SYS_STATUS_SENSOR_ERROR   (1u << 6)
#define SYS_STATUS_SD_ERROR       (1u << 7)
#define SYS_STATUS_SD_FULL        (1u << 8)
#define SYS_STATUS_CONFIG_ERROR   (1u << 9)
#define SYS_STATUS_TIME_SYNCED    (1u << 10)
#define SYS_STATUS_WIFI_CONNECTING (1u << 11)   
#define SYS_STATUS_WIFI_AUTH_FAIL  (1u << 12)   

#define SYS_STATUS_ANY_ERROR (SYS_STATUS_SENSOR_ERROR | SYS_STATUS_SD_ERROR | \
                              SYS_STATUS_SD_FULL | SYS_STATUS_CONFIG_ERROR)

#define SYS_STATUS_MAX_LISTENERS  4

esp_err_t system_status_init(void);
void      system_status_set(uint32_t bits);
void      system_status_clear(uint32_t bits);
uint32_t  system_status_get(void);

/**
 * @brief Regista uma tarefa para ser ativada (notificação de tarefa, apenas sinal) sempre que
 *        algum bit sofrer uma alteração efetiva. A tarefa lê então o estado com a função system_status_get().
 */
esp_err_t system_status_add_listener(TaskHandle_t task);

/**
 * @brief Devolve quais os bits da máscara que foram ativados pelo menos uma vez desde a última
 *        chamada e apaga esse registo. Permite que um leitor detete impulsos curtos que tenha deixado escapar.
 */
uint32_t  system_status_take_latched(uint32_t mask);

/** @brief É semelhante ao add_listener, mas devolve um semáforo binário (utilizável num QueueSet). */
esp_err_t system_status_add_listener_semaphore(SemaphoreHandle_t semaphore);

/** @brief RF18: leituras armazenadas e ainda não confirmadas pelo servidor (escrito pelo armazenamento). */
void      system_status_set_pending(uint32_t count);
uint32_t  system_status_get_pending(void);

/** RF9': passkey de emparelhamento a mostrar no TFT (SYS_PASSKEY_NONE = nenhuma). */
#define SYS_PASSKEY_NONE  UINT32_MAX
void      system_status_set_passkey(uint32_t passkey);
uint32_t  system_status_get_passkey(void);