# ADR 0019: Gestão de energia — DFS, light sleep automático e poupança nos rádios (RF11, RNF8)

* **Data:** 2026-12-03
* **Estado:** Aceite
* **Requisitos associados:** RF11, RNF8, RNF1, RNF2

## Contexto
O RF11 pede que o nó reduza o consumo sem deixar de cumprir os outros requisitos, e o RNF8 fixa a redução mínima face a uma linha de base (para o grupo 4, L = 25 %). O nó tem de continuar a amostrar, a gravar no cartão, a enviar telemetria e, sobretudo, a ser alcançável por BLE a qualquer momento (RF8, RF9', RF10). Por isso o deep sleep fica excluído: apaga a RAM e desliga o rádio, e o BLE deixaria de estar disponível.

Desde a v1 as tarefas bloqueiam em filas, notificações e semáforos sem acordares periódicos (RNF1, ADR 0003 e 0006). Com o CPU parado na idle task na maior parte do tempo, o sistema já está preparado para dormir entre eventos.

## Decisão
1. **Componente `power_mgmt`** (sem tarefa), chamado em `app_main` depois do `config_init()`:
   * `esp_pm_configure()` com `max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ` (160 MHz), `min_freq_mhz = 40` (XTAL) e `light_sleep_enable = true`;
   * fica registado no `audit.log` (código 9003) se a gestão ficou com DFS e light sleep ou só com DFS.
2. **Opções do build** (`sdkconfig.defaults`):
   * `CONFIG_PM_ENABLE=y`;
   * `CONFIG_FREERTOS_USE_TICKLESS_IDLE=y` e `CONFIG_FREERTOS_IDLE_TIME_BEFORE_SLEEP=3`;
   * `CONFIG_BT_LE_SLEEP_ENABLE=y`, para que o controlador BLE possa dormir entre eventos de advertising e de ligação;
   * `CONFIG_ESP_PHY_MAC_BB_PD=y`, que desliga o MAC e o baseband com o rádio parado. É obrigatório com o sleep do BLE no ESP32-C6: sem ele, o `bt.c` do ESP-IDF recusa compilar.
3. **Wi-Fi:** `esp_wifi_set_ps(WIFI_PS_MAX_MODEM)` com `listen_interval = 3`. O rádio só acorda em 1 de cada 3 beacons; os dados pendentes são entregues pelo AP no beacon seguinte.
4. **BLE:** intervalo de advertising entre 1000 e 1200 ms (o valor por omissão do NimBLE é cerca de 40 ms). O nó continua visível ao fim de 1 a 2 s de procura.
5. **CoAP:** sem nada por confirmar, a `coap_io_task` espera 2000 ms em `coap_io_process()` em vez de 1000 ms, para acordar menos vezes.
6. **Periféricos que não podem parar** seguram um PM lock (`esp_pm_lock_create`/`acquire`/`release`):
   * `backlight`: lock `ESP_PM_NO_LIGHT_SLEEP` enquanto o ecrã está aceso, porque o PWM do LEDC para durante o light sleep. O LEDC usa o relógio XTAL (`LEDC_USE_XTAL_CLK`), que se mantém com DFS.
   * O botão BOOT está configurado como fonte de despertar (`gpio_wakeup_enable` + `esp_sleep_enable_gpio_wakeup`).
7. **Apagar o ecrã por inatividade (`screen_timeout_s`):** foi implementado e retirado nesta versão. Nos testes interferia com o funcionamento do ecrã. O campo continua a ser aceite no `config.json` mas não tem efeito.

## Interfaces de gestão de energia usadas
| Interface | Onde | Para quê |
|---|---|---|
| `esp_pm_configure()` | `power_mgmt.c` | DFS 40–160 MHz e light sleep automático |
| `esp_pm_lock_create/acquire/release()` (`ESP_PM_NO_LIGHT_SLEEP`) | `backlight.c` | Manter o PWM do ecrã a funcionar |
| `gpio_wakeup_enable()`, `esp_sleep_enable_gpio_wakeup()` | `backlight.c` | Botão BOOT acorda o chip |
| `esp_wifi_set_ps(WIFI_PS_MAX_MODEM)`, `wifi_config_t.sta.listen_interval` | `wifi_manager.c` | Modem sleep do Wi-Fi |
| `ble_gap_adv_params.itvl_min/itvl_max` | `ble_gap.c` | Advertising mais espaçado |
| Tickless idle do FreeRTOS | `sdkconfig.defaults` | Dormir enquanto não há tarefas prontas |

## Alternativas consideradas
* **Deep sleep entre amostras.** Rejeitada: desliga o BLE e a ligação ao servidor, e cada acordar seria um arranque completo (reassociação Wi-Fi, sessão MQTT/DTLS).
* **Light sleep manual (`esp_light_sleep_start()`) numa tarefa própria.** Obrigaria a saber quando todas as tarefas estão paradas. O light sleep automático do `esp_pm` decide isso a partir do tickless idle, sem acoplar os módulos.
* **Desligar o Wi-Fi entre envios.** A reassociação custa mais energia e tempo do que manter o modem sleep, e atrasaria a entrega (RF5') e o restabelecimento (RF16).
* **Baixar a potência de emissão (`esp_wifi_set_max_tx_power`).** Fica como opção se a redução medida não chegar ao limite do RNF8.

## Medição (RNF8)
* PPK2 em modo amperímetro no jumper J5 da DevKitC: mede-se só o módulo ESP32-C6, sem o TFT, o cartão e o LED.
* **Linha de base:** firmware sem `power_mgmt_init()` e sem `CONFIG_PM_ENABLE`. **Com gestão:** firmware atual. Em ambos: o mesmo URI, o mesmo período de amostragem, o BLE a anunciar sem ligação e o Wi-Fi ligado. Janela de 60 s.
* Resultados: a preencher com as medições (corrente média A e B, redução = (A − B) / A). Ficheiros em `docs/evidences/RF11-RNF8/`.

## Consequências
* Mais RAM: cerca de 5,3 KB por causa do `CONFIG_ESP_PHY_MAC_BB_PD`.
* Com o ecrã sempre aceso, o lock do `backlight` impede o light sleep. A redução medida vem do DFS, do modem sleep do Wi-Fi e do advertising espaçado. Voltar a apagar o ecrã é a forma de ganhar o light sleep.
* As respostas a pedidos vindos do servidor (CoAP `PUT /config`, notificações do broker) podem atrasar até 3 intervalos de beacon (cerca de 300 ms) por causa do `listen_interval`.
* O `sdkconfig` gerado tem de ser apagado (ou feito `idf.py fullclean`) para as novas opções do `sdkconfig.defaults` terem efeito numa máquina que já compilou o projeto.