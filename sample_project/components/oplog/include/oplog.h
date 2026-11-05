#ifndef OPLOG_H
#define OPLOG_H

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <stdint.h>

typedef enum {
    OPLOG_LEVEL_INFO,
    OPLOG_LEVEL_WARN,
    OPLOG_LEVEL_ERROR
} oplog_level_t;

typedef struct {
    int64_t timestamp_ms;
    oplog_level_t level;
    uint16_t event_code;
    char message[64];
} oplog_entry_t;

/**
 * @brief Inicializa o serviço de auditoria com a fila de destino.
 */
esp_err_t oplog_init(QueueHandle_t log_queue);

/**
 * @brief Regista um evento no log de auditoria (não-bloqueante).
 * @note RNF6: Não passar senhas ou credenciais Wi-Fi nesta função!
 */
void oplog_log(oplog_level_t level, uint16_t code, const char *msg);

#endif // OPLOG_H