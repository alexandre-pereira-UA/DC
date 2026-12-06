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

## Atualização 2026-11-20: aviso de mudança de estado (RF3, RNF1)

### Contexto
O LED lia o event group a cada 100 ms e o ecrã a cada 250 ms, só para saber se algo tinha mudado. Um event group não permite esperar por "qualquer bit mudou": `xEventGroupWaitBits()` só espera que bits fiquem a 1. Sem leitura periódica surge outro problema: o `TX_ACTIVE` pode ser ligado e desligado antes de o LED correr, e o pulso amarelo perde-se.

### Decisão
* O `system_status` guarda até 4 *listeners* e avisa-os apenas quando um bit muda de facto em `system_status_set()` / `system_status_clear()`:
  * por **task notification** (`system_status_add_listener()`), usado pela `status_led_task`;
  * por **semáforo binário** (`system_status_add_listener_semaphore()`), usado pela `display_task`, porque um semáforo pode entrar numa QueueSet e uma notificação não.
* O aviso é **só sinal**: quem o recebe lê o estado com `system_status_get()`.
* **Latch:** `system_status_take_latched(mask)` devolve os bits que estiveram a 1 desde a última chamada e limpa esse registo. O LED usa-o para mostrar o amarelo durante pelo menos 300 ms (`TX_PULSE_MIN_MS`), mesmo que a transmissão já tenha terminado.

### Alternativas consideradas
* **Leitura periódica (solução anterior):** simples, mas acorda o CPU sem trabalho (RNF1, RNF8) e pode perder pulsos curtos.
* **`xEventGroupWaitBits()`:** só deteta bits a passar a 1, não deteta bits a passar a 0 (fim de erro, fim de transmissão).
* **Um evento `esp_event` por mudança:** mais pesado e duplicaria o estado fora do event group.

### Consequências
* O `system_status` continua a não incluir cabeçalhos de quem o lê (guarda apenas `TaskHandle_t` e `SemaphoreHandle_t`), mantendo o RNF7.
* O LED só é atualizado quando o estado muda. `status_led_set_state()` passou a ser privada e `status_led_demo_button_start()` foi removida, como previsto neste ADR.

## Atualização 2026-12-06: estado atual
* Bits acrescentados depois da decisão inicial: `CONFIG_ERROR`, `TIME_SYNCED` (ADR 0013), `WIFI_CONNECTING` e `WIFI_AUTH_FAIL` (ADR 0016). O número de pendentes (`system_status_set_pending()`) e a passkey (`system_status_set_passkey()`, RF9') são valores guardados no mesmo componente, fora do event group.
* Os 4 *listeners* (`SYS_STATUS_MAX_LISTENERS`) estão ocupados: LED, ecrã, `ble_task` (estado do provisionamento) e `backlight`. Um novo leitor obriga a aumentar o limite.