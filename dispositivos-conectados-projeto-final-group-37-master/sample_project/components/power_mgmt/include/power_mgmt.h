#pragma once
#include "esp_err.h"

/**
 * RF11: gestão de energia.
 *  - DFS: o CPU desce de 160 para 40 MHz quando há pouco trabalho;
 *  - light sleep automático: com todas as tarefas bloqueadas (RNF1), o chip dorme até ao próximo
 *    evento (temporizador do FreeRTOS, beacon do Wi-Fi, evento BLE, botão BOOT).
 * Os periféricos que não podem parar seguram um PM lock (ex.: PWM do ecrã ligado).
 * Chamar cedo no app_main, antes de arrancar o Wi-Fi e o BLE.
 */
esp_err_t power_mgmt_init(void);
