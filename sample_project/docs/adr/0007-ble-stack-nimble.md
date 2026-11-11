# ADR 0007: Escolha da Pilha BLE NimBLE em Detrimento do Bluedroid

* **Data:** 2026-11-11
* **Estado:** Aceite
* **Requisitos associados:** RF8, RF9, RF10, RF11, RNF1

## Contexto
O microcontrolador ESP32-C6 possui rádio partilhado de 2,4 GHz entre Wi-Fi 6 e Bluetooth 5 (BLE). Com o sistema a executar simultaneamente tarefas de aquisição, ecrã TFT, escrita no SD, telemetria remota (RF5) e o servidor GATT (RF8/RF9), o consumo de memória RAM (Heap) e o tamanho da partição Flash de 1 MB tornam-se fatores críticos.

## Decisão
Adotar a pilha **Apache NimBLE** (`CONFIG_BT_NIMBLE_ENABLED=y`) integrada nativamente no componente `bt` do ESP-IDF v6.1, configurada exclusivamente no papel de periférico (`ROLE_PERIPHERAL`).

## Alternativas Consideradas
* **Bluedroid:** Stack padrão histórica do Android/ESP-IDF. Rejeitada por alocar significativamente mais RAM em repouso e ocupar mais ~200 KB de Flash com funcionalidades não utilizadas (Classic Bluetooth).
* **ESP-Hosted:** Sobredimensionada, destinada a co-processadores externos.

## Consequências
* Menor pegada de memória RAM e Flash, essencial para a coexistência harmoniosa com Wi-Fi.
* Compatibilidade total e estável com o controlador Bluetooth do ESP32-C6.