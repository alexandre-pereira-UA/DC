# ADR 0001: Uso de FreeRTOS Message Buffer na Aquisição do Sensor

* **Data:** 2026-10-27
* **Estado:** Aceite

## Contexto
O requisito da tarefa (RF1) exige a entrega de amostras de temperatura e humidade ao resto do sistema sem acoplamento direto nem bloqueio de tarefas consumidoras.

## Decisão
Adotar o FreeRTOS Message Buffer (`MessageBufferHandle_t`) como o mecanismo de saída da `sensor_task`. 

## Alternativas Consideradas
* **Queue:** Tradicional, mas com sobrecarga de cópia de estruturas fixas.
* **Stream Buffer:** Não preserva fronteiras de mensagens discretas (orientado a stream contínuo de bytes).

## Consequências
* O Message Buffer é estritamente *Single-Producer, Single-Consumer* (SPSC). Para suportar múltiplos consumidores (TFT, SD, Telemetria, BLE), é obrigatória a existência de uma tarefa intermediária (`dispatcher_task`) que leia o buffer e faça a replicação das mensagens.