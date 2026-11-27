#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

typedef struct {
    void (*on_connected)(void);         
    void (*on_disconnected)(void);
    void (*on_delivered)(int id);       
    void (*on_lost)(int id);            
} transport_callbacks_t;

typedef struct {
    const char *name;
    bool      (*handles)(const char *uri);                    
    esp_err_t (*start)(const char *uri, const transport_callbacks_t *cb);
    void      (*stop)(void);
    int       (*send)(const char *path, const char *payload, size_t len);
} transport_t;

extern const transport_t transport_mqtt;   
extern const transport_t transport_coap;       