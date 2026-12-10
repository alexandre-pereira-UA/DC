#include "system_status.h"
#include "freertos/event_groups.h"

static EventGroupHandle_t s_group = NULL;
static uint32_t s_latched_bits = 0;
static uint32_t s_pending = 0;
static uint32_t s_passkey = SYS_PASSKEY_NONE;          
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

typedef struct {
    TaskHandle_t task;           
    SemaphoreHandle_t semaphore;  
} status_listener_t;

static status_listener_t s_listeners[SYS_STATUS_MAX_LISTENERS];
static size_t s_listener_count = 0;

// Cria o grupo que guarda os avisos do sistema.
esp_err_t system_status_init(void) {
    if (s_group == NULL) {
        s_group = xEventGroupCreate();
    }
    return (s_group != NULL) ? ESP_OK : ESP_ERR_NO_MEM;
}

// Avisa todas as tarefas e semáforos registados.
static void notify_listeners(void) {
    for (size_t i = 0; i < s_listener_count; i++) {
        if (s_listeners[i].task)      xTaskNotifyGive(s_listeners[i].task);
        if (s_listeners[i].semaphore) xSemaphoreGive(s_listeners[i].semaphore);
    }
}

// Guarda uma tarefa ou um semáforo para o avisar de mudanças.
static esp_err_t add_listener(TaskHandle_t task, SemaphoreHandle_t semaphore) {
    esp_err_t result = ESP_ERR_NO_MEM;
    taskENTER_CRITICAL(&s_lock);
    if (s_listener_count < SYS_STATUS_MAX_LISTENERS) {
        s_listeners[s_listener_count++] = (status_listener_t){ task, semaphore };
        result = ESP_OK;
    }
    taskEXIT_CRITICAL(&s_lock);
    return result;
}

// Regista uma tarefa para ser avisada quando o estado mudar.
esp_err_t system_status_add_listener(TaskHandle_t task) {
    return task ? add_listener(task, NULL) : ESP_ERR_INVALID_ARG;
}

// Regista um semáforo para ser avisado quando o estado mudar.
esp_err_t system_status_add_listener_semaphore(SemaphoreHandle_t semaphore) {
    return semaphore ? add_listener(NULL, semaphore) : ESP_ERR_INVALID_ARG;
}

// Ativa os avisos indicados e informa os ouvintes se houve mudança.
void system_status_set(uint32_t bits) {
    if (s_group == NULL) return;
    uint32_t before = (uint32_t)xEventGroupGetBits(s_group);
    xEventGroupSetBits(s_group, bits);

    taskENTER_CRITICAL(&s_lock);
    s_latched_bits |= bits;
    taskEXIT_CRITICAL(&s_lock);

    if ((before & bits) != bits) {         
        notify_listeners();
    }
}

// Desativa os avisos indicados e informa os ouvintes se houve mudança.
void system_status_clear(uint32_t bits) {
    if (s_group == NULL) return;
    uint32_t before = (uint32_t)xEventGroupGetBits(s_group);
    xEventGroupClearBits(s_group, bits);
    if ((before & bits) != 0) {
        notify_listeners();
    }
}

// Devolve os avisos ativos do sistema.
uint32_t system_status_get(void) {
    return s_group ? (uint32_t)xEventGroupGetBits(s_group) : 0;
}

// Devolve e limpa os avisos guardados que pertencem à máscara.
uint32_t system_status_take_latched(uint32_t mask) {
    taskENTER_CRITICAL(&s_lock);
    uint32_t seen = s_latched_bits & mask;
    s_latched_bits &= ~mask;
    taskEXIT_CRITICAL(&s_lock);
    return seen;
}

// Atualiza o número de medições ainda por enviar.
void system_status_set_pending(uint32_t count) {
    taskENTER_CRITICAL(&s_lock);
    bool changed = (s_pending != count);
    s_pending = count;
    taskEXIT_CRITICAL(&s_lock);
    if (changed) {
        notify_listeners();             
    }
}

// Devolve o número de medições ainda por enviar.
uint32_t system_status_get_pending(void) {
    taskENTER_CRITICAL(&s_lock);
    uint32_t count = s_pending;
    taskEXIT_CRITICAL(&s_lock);
    return count;
}

// Atualiza o código de emparelhamento BLE apresentado.
void system_status_set_passkey(uint32_t passkey) {
    taskENTER_CRITICAL(&s_lock);
    bool changed = (s_passkey != passkey);
    s_passkey = passkey;
    taskEXIT_CRITICAL(&s_lock);
    if (changed) notify_listeners();
}

// Devolve o código de emparelhamento BLE atual.
uint32_t system_status_get_passkey(void) {
    taskENTER_CRITICAL(&s_lock);
    uint32_t pk = s_passkey;
    taskEXIT_CRITICAL(&s_lock);
    return pk;
}