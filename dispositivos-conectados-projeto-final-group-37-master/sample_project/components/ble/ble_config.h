#pragma once
/* Cabeçalho privado do componente BLE: serviço de configuração proprietário (RF9) usado
 * para o aprovisionamento no terreno (RF10). Não está em include/: apenas ble_gap.c e
 * ble_task.c o utilizam. */
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "host/ble_uuid.h"

/** @brief Constrói os UUIDs do serviço a partir da configuração (ble_uuid_base), regista
 *         o serviço GATT e cria a fila de comandos. Chamar antes de iniciar o host NimBLE. */
esp_err_t ble_config_init(void);

/** @brief Fila de comandos aceites pelas escritas GATT; processada por ble_task (não pela
 *         tarefa do host NimBLE), para que escritas lentas no SD nunca bloqueiem a pilha BLE. */
QueueHandle_t ble_config_get_cmd_queue(void);

/** @brief Executa um comando da fila (alteração do período ou aplicação da rede). No
 *         contexto de ble_task. */
void ble_config_process_next_cmd(void);

/** @brief Notifica os clientes subscritos de que o estado do aprovisionamento mudou. */
void ble_config_notify_status(void);

/** @brief UUID de 128 bits do serviço para a resposta ao scan, ou NULL se o serviço estiver desativado. */
const ble_uuid128_t *ble_config_get_service_uuid(void);