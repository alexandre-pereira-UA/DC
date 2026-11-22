# ADR 0012: Cartão microSD como fila persistente de entrega (RF4', RF17)

* **Data:** 2026-11-21
* **Estado:** Aceite (lado do armazenamento; a telemetria passa a usá-lo com o RF5'/RF17)
* **Requisitos associados:** RF4, RF4', RF17, RNF1, RNF7

## Contexto
Na v2.0 o cartão passa a ser a fila persistente das leituras: o estado de entrega de cada registo tem de sobreviver a reinícios, a entrega é por ordem de `seq` e os dados pendentes nunca podem ser apagados por indisponibilidade da rede. Na v1.0 as leituras iam para um `readings.csv` sem estado de entrega e a telemetria guardava os pendentes num anel em RAM.

## Decisão
1. **Segmentos** `queue/qNNNNNN.csv` com até 1000 registos cada. Cada registo é uma linha CSV de **largura fixa (70 B)**: `format_version,seq,utc,uptime_ms,flags,temp_c,hum_pct`, com a hora UTC em ISO 8601 (`2026-11-22T17:33:15.250Z`, sempre 24 caracteres). A posição de cada registo é calculada diretamente (`cabeçalho + índice × 70`) e uma linha meio escrita por falha de energia é cortada no arranque seguinte (`truncate`).
2. Cada escrita termina com `fflush` + `fsync`: quando `squeue_append()` devolve sucesso, o registo sobrevive a um corte de energia.
3. **Cursor de entrega** em `queue/cursor.dat` com **dois slots (A/B)**, cada um com número de geração e CRC32. Escreve-se sempre o slot mais antigo; no arranque usa-se o slot válido com a geração mais alta. Um corte durante a escrita deixa o outro slot intacto. Como a entrega é por ordem, basta um cursor (próximo registo por entregar e último `seq` confirmado), sem estado por registo.
4. **Cartão cheio:** apagam-se apenas segmentos totalmente confirmados. Se não houver nenhum, o nó sinaliza `SD_FULL` e conta as amostras perdidas.
5. **API** em `storage.h` para outras tarefas: `storage_peek_pending()`, `storage_ack_up_to()`, `storage_get_pending_count()` e `storage_set_pending_listener()`. Depois de cada registo gravado, a `storage_task` faz `xTaskNotifyGive()` ao *listener*: a notificação **só sinaliza**; os dados são lidos através da API, sob o mutex do SPI.
6. O código da fila fica em `storage_queue.c` / `storage_queue.h`, privados ao componente.
7. O `readings.csv` deixa de ser escrito: os segmentos são o registo das leituras.

## Alternativas consideradas
* **Um único ficheiro crescente:** não permite libertar espaço sem reescrever o ficheiro.
* **Estado de entrega por registo (flag em cada linha):** obriga a reescrever linhas já gravadas; desnecessário com entrega por ordem.
* **Cursor em NVS:** atómico e simples, mas separa o estado de entrega dos dados (um cartão trocado ficaria inconsistente).
* **Formato binário:** mais compacto, mas deixa de ser legível no PC para auditoria.

## Consequências
* Com 70 B por registo e uma amostra por minuto (~100 KB/dia), um cartão de 1 GB guarda décadas sem rede: o cartão cheio é um limite físico documentado.
* Cada amostra custa uma escrita com `fsync` (energia, RNF8): o agrupamento de escritas fica como otimização possível.
* Um registo que não seja interpretável bloqueia a leitura da fila nesse ponto (erro devolvido à telemetria); fica identificado como limitação.