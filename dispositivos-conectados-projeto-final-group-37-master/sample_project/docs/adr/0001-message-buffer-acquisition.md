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

## Atualização 2026-11-04: dimensionamento e comportamento quando enche
* **Dimensão:** 5 amostras. Cada mensagem ocupa `sizeof(sensor_sample_t)` (32 B com *padding*) + 4 B de cabeçalho do Message Buffer = 36 B, logo 180 B no total (`MSG_BUFFER_CAPACITY_SAMPLES` em `main/app_main.c`).
* **Justificação:** o único leitor é a `dispatcher_task` (prioridade 5, bloqueada em `xMessageBufferReceive`), que acorda assim que há uma amostra e só faz cópias para filas com timeout 0. O período mínimo de amostragem é 1 s, portanto 5 posições toleram um atraso do dispatcher de vários segundos antes de haver perda. Uma capacidade maior só esconderia um problema real.
* **Quando enche:** `xMessageBufferSend()` com timeout 0 devolve menos bytes do que o pedido. A `sensor_task` descarta a amostra **nova**, escreve um aviso e nunca bloqueia (RNF1). A perda fica visível como lacuna no `counter`, que é incrementado em cada tentativa.
