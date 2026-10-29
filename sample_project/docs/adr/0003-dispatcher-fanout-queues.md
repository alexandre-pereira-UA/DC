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