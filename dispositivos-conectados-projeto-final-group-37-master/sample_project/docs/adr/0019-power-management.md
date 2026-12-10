# ADR 0019: Gestão de energia e orçamento energético (RF11, RNF8)

* **Data:** 2026-12-04;
* **Estado:** Aceite
* **Requisitos associados:** RF11, RNF8, RF6, RF8, RF9', RF14, RF7', RNF1

## Contexto
O RNF8 (orçamento energético) exige que, com período de amostragem ≥ 60 s, a corrente média da v2.0 seja **≤ L % da corrente medida na v1.0**, no mesmo cenário de funcionamento e com o mesmo período de amostragem. Para o grupo (D = 6), **L = 25**. A conformidade é demonstrada por medição e por um perfil de consumo com os patamares de corrente e o estado do sistema em cada um. O BLE tem de continuar descobrível e a telemetria operacional, dentro das janelas documentadas pelo grupo.

A versão anterior deste ADR assumia, por engano, uma redução de 25 % face a uma linha de base sem gestão de energia. Esta versão corrige a definição e regista as medições.

**Cenário de medição** (igual para a v1.0 e a v2.0):
* PPK2 em modo amperímetro no jumper J5 da ESP32-C6-DevKitC-1, como no Lab 7, a 10 kS/s;
* placa alimentada e monitorizada pela porta USB-UART;
* `sampling_period` de 60 s, URI `ws://test.mosquitto.org:8080`, o mesmo hotspot (2,4 GHz) e o portátil fora do hotspot;
* potenciómetro no máximo (fim do curso, a única posição reprodutível), BLE a anunciar e nenhum cliente BLE ligado;
* média calculada sobre 180 s (3 ciclos), excluindo o arranque.

Nesta montagem, a corrente medida inclui a luz de fundo do TFT, que se revelou alimentada pelo mesmo ramo do J5.

## Decisão
1. **DFS e light sleep automático** (`power_mgmt`): `esp_pm_configure()` com 40–160 MHz e `light_sleep_enable = true`. É chamado no fim do `app_main`, depois de todos os periféricos configurados.
   * Opções do build: `CONFIG_PM_ENABLE`, `CONFIG_FREERTOS_USE_TICKLESS_IDLE` (com `IDLE_TIME_BEFORE_SLEEP = 3`), `CONFIG_BT_LE_SLEEP_ENABLE` e `CONFIG_ESP_PHY_MAC_BB_PD` (obrigatória com o sleep do BLE no ESP32-C6).
2. **PWM do ecrã ativo durante o sono, sem PM lock.**
   * O canal LEDC usa `LEDC_SLEEP_MODE_KEEP_ALIVE` com o relógio XTAL, e o ecrã continua aceso com o chip a dormir.
   * O PM lock `NO_LIGHT_SLEEP`, que antes impedia o sono com o ecrã aceso, foi removido.
3. **Pinos fixos durante o sono:** `gpio_sleep_sel_dis()` no RST, CS e DC do TFT, no CS do SD, no CLK e MOSI do SPI, no LED WS2812 e no marcador do RF16. Sem isto, o isolamento dos GPIO no light sleep deixaria estas linhas a flutuar.
4. **Brilho mínimo sem interação:** a luz desce para `min_duty_pct` (1 % no `config.json`) ao fim de 5 s sem interação. Só se aplica com `sampling_period` ≥ 45 s; com períodos curtos o ecrã acenderia a cada leitura.
   * O brilho volta ao valor do potenciómetro com: o potenciómetro, o botão BOOT (que também acorda o chip do light sleep), uma passkey (o ecrã nunca escurece enquanto ela está visível), uma entrada ou saída de provisionamento, o aparecimento ou desaparecimento de um erro, a ligação ou queda do Wi-Fi, a disponibilidade do servidor de telemetria e a ligação BLE.
   * Cada leitura nova mantém o brilho normal durante 5 s.
   * O potenciómetro é lido a cada 500 ms (`period_ms`).
5. **Janelas de rádio:**
   * Wi-Fi: `WIFI_PS_MAX_MODEM` com `listen_interval = 20` beacons (~2 s);
   * Wi-Fi: `CONFIG_ESP_WIFI_SLP_DEFAULT_MIN_ACTIVE_TIME = 10` ms, `MAX_ACTIVE_TIME = 60` s e `WAIT_BROADCAST_DATA_TIME = 10` ms;
   * Wi-Fi: potência máxima de transmissão limitada a 10 dBm (`esp_wifi_set_max_tx_power(40)`, em unidades de 0,25 dBm), suficiente para o hotspot próximo.
   * BLE: advertising a 3000–3200 ms (o valor por omissão do NimBLE é ~40 ms).
   * LED de estado WS2812 com brilho a 25 % (as mesmas cores; poupa ~1 mA, medido).
6. **Deteção de falhas independente do período:** verificação a cada 10 s entre leituras, com um I2C probe ao DHT20 e um CMD13 ao cartão SD. Deteta falhas e recuperações em ≤ 10 s sem impacto mensurável na média.
7. **Sem deep sleep** (ver Alternativas).

## Interfaces de gestão de energia usadas
| Interface | Onde | Para quê |
|---|---|---|
| `esp_pm_configure()` | `power_mgmt.c` | DFS 40–160 MHz e light sleep automático |
| `ledc_channel_config_t.sleep_mode = LEDC_SLEEP_MODE_KEEP_ALIVE` | `backlight.c` | PWM do ecrã ativo durante o light sleep |
| `gpio_sleep_sel_dis()` | `app_main.c`, `backlight.c` | Pinos do TFT, SD, SPI, LED, marcador e potenciómetro fixos no sono |
| `gpio_wakeup_enable()`, `esp_sleep_enable_gpio_wakeup()` | `backlight.c` | O BOOT acorda o chip e repõe o brilho |
| `esp_wifi_set_ps(WIFI_PS_MAX_MODEM)`, `wifi_config_t.sta.listen_interval` | `wifi_manager.c` | Modem sleep do Wi-Fi, com acordar a cada ~2 s |
| `CONFIG_ESP_WIFI_SLP_DEFAULT_*` | `sdkconfig.defaults` | Menos tempo acordado e menos pacotes de manutenção |
| `ble_gap_adv_params.itvl_min/itvl_max` | `ble_gap.c` | Advertising a ~3 s |
| `esp_pm_dump_locks()` com `CONFIG_PM_PROFILING` | `app_main.c` (só em diagnóstico) | Percentagem de tempo em sono e locks ativos |
| `esp_wifi_set_max_tx_power(40)` | `wifi_manager.c` | Menos corrente em cada transmissão |

## Medições
| Etapa | Média | Em relação à v1.0 | Observação no perfil |
|---|---|---|---|
| v1.0 (linha de base, medição final) | **79,49 mA** (180 s) | 100 % | Base ~70 mA, rádio quase sempre ativo. Uma medição anterior, com o hotspot do telemóvel, deu 79,67 mA; as etapas intermédias abaixo foram calculadas sobre esse valor |
| v2.0: DFS, modem sleep, advertising a 1 s | 40,34 mA (180 s) | 50,6 % | Base ~45 mA: o PM lock do ecrã impede o sono |
| + PWM KEEP_ALIVE, sem PM lock, pinos fixos | 32,24 mA (60 s) | ~40 % | Profiling: 82 % em sono, mas fundo ~22 mA |
| Diagnóstico: sem BLE / sem Wi-Fi | fundo ~22–23 mA | — | Os rádios não explicam o fundo |
| Diagnóstico: potenciómetro no mínimo | fundo ~3 mA | — | **A luz do ecrã consome ~20 mA** |
| + brilho mínimo, `listen_interval`, BLE a 2 s | 23,11 mA (60 s) | 29,0 % | Fundo ~2 mA; a média vem dos acordares do Wi-Fi |
| + tempos de atividade do Wi-Fi | 23,20 mA (60 s) | 29,1 % | Sem melhoria mensurável |
| + LED de estado a 25 % (versão final) | **18,81 mA** (180 s) | **23,7 %** | Fundo ~2 mA; picos do Wi-Fi/BLE e um bloco por leitura a cada 60 s |
| Fora do cenário: v2.0 com um telemóvel ligado por BLE | 25,55 mA (180 s) | 32,1 % | Custo de uma ligação BLE ativa (~6–7 mA) |
| **Alvo do RNF8** | **≤ 19,87 mA** | ≤ 25 % | |

Evidências em `docs/evidences/RF11-RNF8/`: capturas de 180 s, do ciclo de 60 s e do zoom de 100 ms, e os ficheiros `.ppk2` da v1.0 e da v2.0.

**Perfil de consumo da v2.0** (patamares e estado do sistema em cada um):
* **~2 mA:** chip em light sleep, ecrã a 1 %, Wi-Fi associado e BLE a anunciar;
* **~25 mA durante dezenas de ms:** CPU acordado a processar eventos (pilha TCP/IP, tarefas);
* **~110 mA durante ~10 ms:** rádio Wi-Fi a receber (beacon ou dados);
* **150 a 250 mA, picos curtos:** transmissão Wi-Fi ou advertising BLE;
* **uma vez por ciclo:** leitura do sensor, escrita no SD e envio da telemetria, com o ecrã no brilho normal durante 5 s.

## Resultado
A v2.0 consome **23,7 % da v1.0** (18,81 mA contra 79,49 mA, 180 s, mesmo cenário), uma **redução de 76,3 %**. O limite de 25 % (≤ 19,87 mA) **é cumprido**, com uma margem de ~1 mA. Com o chip a dormir e o ecrã no mínimo, quase toda a média restante vem de manter o Wi-Fi associado ao AP e a ligação TCP do MQTT/WS sempre aberta.

Com um telemóvel ligado por BLE a média sobe para 25,55 mA. Esse caso está fora do cenário do RNF8, que pede o BLE descobrível e sem ligação ativa; com uma ligação, o nó deixa de anunciar.

## Alternativas consideradas
* **Deep sleep entre amostras.** Rejeitada: desliga o BLE, que o RNF8 exige descobrível, e a ligação de telemetria. Cada acordar seria um arranque completo com nova associação Wi-Fi e nova sessão MQTT/DTLS.
* **Apagar o ecrã por completo, ou ligá-lo só por botão.** O brilho mínimo automático foi preferido: mantém os valores legíveis e não depende de o utilizador se lembrar de carregar no botão. A diferença entre 1 % e apagado é residual.
* **Janelas de Wi-Fi** (desligar o Wi-Fi entre envios e ligá-lo a cada 60 s só para enviar). Baixaria mais a média, mas **não foi necessária**, porque a meta foi cumprida sem ela, e tem custos:
  * o servidor CoAP e a configuração remota só ficariam acessíveis dentro das janelas;
  * exige alterações profundas no `wifi_manager` e na telemetria;
  * obriga a repetir os testes de todos os transportes.
  
  Manter o Wi-Fi ligado deixa o nó sempre contactável e deteta a queda do servidor sem esperar pela janela seguinte.
* **Mudar o transporte para CoAP (UDP, sem ligação TCP aberta).** Não foi medida: a v1.0 só suportava MQTT e WS, por isso deixaria de ser o mesmo cenário.

## Consequências
* O BLE continua sempre descobrível, e a telemetria e o servidor CoAP sempre disponíveis.
* Os pedidos que chegam ao nó (CoAP `PUT /config`, configuração por MQTT) podem demorar até ~2 s a ser atendidos, por causa do `listen_interval`.
* Com amostragem ≥ 45 s, o ecrã fica no mínimo fora das interações e durante 5 s após cada leitura. Com períodos curtos, o comportamento é o da v1.0.
* O campo `screen_timeout_s` do `config.json` continua a ser aceite, mas não tem efeito: os tempos do brilho mínimo são constantes do `backlight.c`.
* O `CONFIG_PM_PROFILING` tem de estar desligado nas medições.
* Para as opções novas do `sdkconfig.defaults` terem efeito, é preciso apagar o `sdkconfig` local.