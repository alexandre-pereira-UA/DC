#pragma once
#include "esp_err.h"

/**
 * Gestão de energia.
 *  - DFS: o CPU desce de 160 para 40 MHz quando há pouco trabalho;
 *  - light sleep automático: com todas as tarefas bloqueadas, o chip dorme até ao próximo
 *    evento (temporizador do FreeRTOS, beacon do Wi-Fi, evento BLE, botão BOOT).
 * Os periféricos que não podem parar seguram um PM lock (tipo o PWM do ecrã ligado).
 */
esp_err_t power_mgmt_init(void);
