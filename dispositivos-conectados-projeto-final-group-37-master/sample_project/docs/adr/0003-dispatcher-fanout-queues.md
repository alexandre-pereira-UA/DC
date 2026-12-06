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

## Atualização 2026-11-20: consumidores sem acordares periódicos (RNF1)
* **storage_task:** deixa de esperar na fila de amostras com timeout de 100 ms e de testar o cartão a cada 1 s. Passa a esperar numa QueueSet com a fila de amostras e a fila de log (xQueueSelectFromSet): com o cartão presente bloqueia sem timeout; sem cartão, o timeout é o tempo até à próxima tentativa de remontagem (3 s).
* **Deteção de remoção do cartão:** passa a ser feita pela primeira escrita que falha (no máximo um período de amostragem depois), em vez da leitura de um setor a cada segundo. Troca-se uma deteção ligeiramente mais tardia por não acordar o CPU nem ocupar o SPI sem haver trabalho (RNF1, preparação do RNF8).
* **Sem cartão**, as entradas de log também são descartadas e contadas (antes ficavam na fila até a encher). Ao remontar, é escrita no audit.log uma entrada com o número de amostras e de entradas de log perdidas.
Uma fila só pode entrar numa QueueSet vazia: as entradas de log geradas durante o arranque são retiradas e reenviadas em storage_start_task().
* **display_task:** deixa o timeout de 250 ms. Espera numa QueueSet com a sua fila de amostras e um semáforo binário dado pelo system_status quando o estado muda (ver ADR 0006).

## Atualização 2026-12-01: consumidor `live` (RF14)
* Novo consumidor do dispatcher, `live`, com fila de 2 posições, passado à telemetria em `telemetry_start(live_queue)`. Serve só para os observadores CoAP: a telemetria fica com a leitura mais recente e descarta as outras.
* É subscrito **antes** do `storage`: o dispatcher entrega pela ordem de subscrição, por isso a leitura já está na fila `live` quando o `storage` acorda a telemetria depois de gravar no cartão.
* Fica com 4 dos 6 consumidores possíveis (`SAMPLE_HUB_MAX_SUBSCRIBERS`).

## Atualização 2026-12-06: deteção da remoção do cartão sem escritas
* A remoção do cartão deixou de depender da primeira escrita que falha: a `storage_task` envia um CMD13 (`sdmmc_get_status`) a cada 10 s (`SD_HEALTH_CHECK_MS`). A deteção passa a ser em ≤ 10 s, qualquer que seja o período de amostragem (ver ADR 0019, ponto 6).
