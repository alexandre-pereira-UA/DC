#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

typedef struct {
    void (*on_connected)(void);
    void (*on_disconnected)(void);
    void (*on_delivered)(int id);
    void (*on_lost)(int id);
    void (*on_command)(const char *data, size_t len);   /* RF7': configuração recebida do servidor */
} transport_callbacks_t;

typedef struct {
    const char *name;
    bool      (*handles)(const char *uri);
    /* cmd_path: onde o servidor envia a configuração (MQTT: tópico subscrito) */
    esp_err_t (*start)(const char *uri, const char *cmd_path, const transport_callbacks_t *cb);
    void      (*stop)(void);                                   /* síncrono: ao voltar já não há callbacks */
    int       (*send)(const char *path, const char *payload, size_t len);
    /* RF14: leitura mais recente, para observadores (NULL se o transporte não tiver) */
    void      (*live)(const char *payload, size_t len);
} transport_t;

extern const transport_t transport_mqtt;
extern const transport_t transport_coap;