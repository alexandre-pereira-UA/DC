# ADR 0006: Estado do sistema por event group (`system_status`)

* **Data:** 2026-11-04
* **Estado:** Aceite
* **Requisitos associados:** RF2, RF3, RNF1, RNF7

## Contexto
O LED (RF3) e o ecrã (RF2) têm de refletir o estado de módulos que ainda nem existem (rede, BLE, SD, sensor). Se o LED chamasse cada módulo, ou cada módulo chamasse o LED, ficariam acoplados.

## Decisão
Criar `components/system_status/`, um event group com bits de estado (`WIFI_UP`, `SERVER_UP`, `BLE_ADV`, `BLE_CONN`, `PROVISIONING`, `TX_ACTIVE`, `SENSOR_ERROR`, `SD_ERROR`, `SD_FULL`). Cada módulo **escreve** apenas os seus bits; o LED e o ecrã só **leem**. Prioridade do LED: azul (`PROVISIONING`) > vermelho (qualquer erro) > amarelo (`TX_ACTIVE`) > verde.

## Alternativas consideradas
* **API do LED chamada diretamente por cada módulo:** simples, mas obriga todos os módulos a incluir `status_led.h` e deixa o LED com o último "set" de quem chamou.
* **`esp_event` com um evento por mudança:** mais flexível, mas mais pesado para um estado que é só "bit ligado/desligado".

## Consequências
* O LED e o ecrã não incluem nenhum cabeçalho de rede ou BLE (RNF7).
* Os bits `TX_ACTIVE` e `PROVISIONING` serão postos pelos módulos de telemetria e BLE quando existirem. Até lá, o arranque mostra um auto-teste das quatro cores e o botão BOOT cicla amarelo/azul (`status_led_demo_button_start`, a remover).
* Eventos pontuais (por exemplo "configuração alterada") **não** são bits: ficam para `esp_event`, porque num event group com vários leitores ninguém sabe quem os limpa.
