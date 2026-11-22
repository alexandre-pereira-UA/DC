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

## Atualização 2026-11-20: novo tamanho de sensor_sample_t (RF1)
* Os campos de "sensor_sample_t" foram reordenados do maior para o menor (int64_t timestamp_ms primeiro, os dois uint8_t no fim). 
* A estrutura passou de 32 B (6 B eram padding entre flags e timestamp_ms) para 24 B. O tamanho fica garantido por "_Static_assert(sizeof(sensor_sample_t) == 24)" em components/sample_data/include/sample_data.h: se a estrutura mudar, o build falha até este ADR ser revisto.
* **Dimensão:** mantém-se a capacidade de 5 amostras. Cada mensagem ocupa 24 B + 4 B de cabeçalho do Message Buffer = 28 B, logo 140 B no total (antes 180 B). sample_hub_init() calcula o tamanho com sizeof, por isso o código do buffer não mudou.
* A justificação da capacidade e o comportamento quando enche (descartar a amostra nova, sem bloquear) mantêm-se.
* **Clarificação:** O Message Buffer é o mecanismo de aquisição sorteado para o grupo. A consequência estrutural dessa escolha é a indicada acima: sendo SPSC, obriga a um único leitor (dispatcher_task) que replica as amostras para os consumidores. 

## Atualização 2026-11-21: amostra v2 com `seq` e UTC (RF4')
* `sensor_sample_t` passou a `format_version` 2: `uptime_ms` (`int64_t`), `utc_ms` (`int64_t`), `seq` (`uint32_t`, substitui `counter`), `temperature`, `humidity`, `format_version` e `flags` (novo flag `SAMPLE_FLAG_TIME_VALID`). Com os campos do maior para o menor, a estrutura tem **32 B**, garantido pelo `_Static_assert`.
* **Dimensão:** mantém-se a capacidade de 5 amostras: 5 × (32 B + 4 B de cabeçalho) = **180 B**. A justificação e o comportamento quando o buffer enche não mudam; a perda passa a ser visível como lacuna no `seq`.