# ADR 0003: Arquitetura de Distribuição de Dados via Dispatcher e Filas Dedicadas

* **Data:** 2026-10-28
* **Estado:** Aceite

## Contexto
Para cumprir o RNF1 e RNF2, a perda de ligação de rede (Wi-Fi) ou a lentidão na escrita do cartão SD não podem interromper a amostragem nem bloquear o ecrã ou o BLE.

## Decisão
Criar uma `dispatcher_task` que lê do Message Buffer e entrega cópias da amostra a filas dedicadas por consumidor (`queue_telemetry`, `queue_storage`, `queue_display`, `queue_ble`), com políticas de descarte independentes.

## Consequências
* Telemetria e Display usam descarte de amostras antigas (*drop oldest*) quando as filas enchem.
* O Storage regista evento de erro em caso de saturação de fila.
* Nenhuma tarefa consumidora bloqueia as restantes.

## Atualização 2026-11-04: implementação
* O dispatcher passou de `main/app_main.c` para o componente `components/sample_hub/` (`sample_hub.h`, `sample_hub.c`). O `main` só liga módulos.
* **O ecrã deixou de ser chamado pelo dispatcher.** Passou a ser um consumidor como os outros: `display_task` com a sua fila (`display`, profundidade 2). Assim, uma atualização de 25 ms ou a espera pelo mutex do SPI já não atrasa a entrega ao `storage`.
* **Política de descarte: "drop newest"** (o dispatcher envia com timeout 0 e, se a fila está cheia, perde a amostra nova). É a política segura, porque o dispatcher não precisa de ler da fila do consumidor. É registada a 1.ª perda e depois uma em cada 100, para não inundar o `audit.log`.
* Se o cartão SD não montar, o `storage` **não** se subscreve, logo nenhuma fila enche sem consumidor.
* O tipo partilhado `sensor_sample_t` passou para `components/sample_data/`, para o `storage` não depender do módulo `sensor`.
