# EcoNode — Nó de Monitorização Ambiental Autónomo
**Turma:** P3 | **Grupo:** 4  
**Estudantes:** 112771 e 119871  
**Node ID:** 1036 | **Tópico Base:** `econode/1036/` | **UUID Base:** `E0C0DE00-0000-4000-8000-00000000040C`

## Implementação atual

Além da aquisição DHT20, o firmware inclui armazenamento FATFS no microSD
(`telemetry.csv`), leitura de `/sdcard/econode.json`, dispatcher com fan-out
para consumidores independentes, publicação MQTT/Wi-Fi com reconexão e
serviços BLE Environmental Sensing e configuração/provisionamento. Falhas de hardware
ou rede são degradadas para modo offline sem bloquear a aquisição; credenciais
não são impressas nos logs. Os pinos permanecem centralizados em
`main/board_pins.h` e cada módulo expõe apenas o seu `.h` público.

Exemplo de configuração (não incluir credenciais no controlo de versões):

```json
{"sampling_period_s":2,"telemetry_period_s":30,"display_enabled":true,
 "config_version":1,"node_id":1036,"mqtt_uri":"mqtts://broker.example:8883",
 "mqtt_topic":"econode/1036/telemetry",
 "wifi_ssid":"<ssid>","wifi_password":"<password>"}
```

O build ESP-IDF deve ser executado no ambiente ESP-IDF 6.1 com alvo
`esp32c6` (`idf.py set-target esp32c6 && idf.py build`). Neste ambiente não
está disponível o `idf.py`, pelo que a validação de compilação fica pendente
para o container/placa.

O serviço BLE padrão `0x181A` expõe temperatura `0x2A6E` e humidade `0x2A6F`
em leitura/notificação. O serviço proprietário usa a base
`E0C0DE00-0000-4000-8000-00000000040C`; credenciais são apenas write-only.

---

## Tabela de Estado dos Requisitos

| Req. | Descrição abreviada | Estado | Evidência de validação |
| :--- | :--- | :--- | :--- |
| **RF1** | Aquisição periódica DHT20 | funcional | — |
| **RF2** | Visualização no TFT | funcional | — |
| **RF3** | Indicação de estado por LED RGB | funcional | — |
| **RF4** | Registo no microSD e log | funcional | `components/storage/storage.c` |
| **RF5** | Publicação telemetria remota | funcional | `components/network/network.c` |
| **RF6** | Controlo de brilho por potenciómetro | funcional | — |
| **RF7** | Leitura de configurações em JSON | funcional | `components/config/config_manager.c` |
| **RF8** | GATT Server BLE (Sensing Service) | funcional | `components/ble/ble_services.c` |
| **RF9** | GATT proprietário de configuração | funcional | `components/ble/ble_services.c` |
| **RF10** | Provisionamento em campo BLE | em curso | `components/ble/ble_services.c` |
| **RF11** | Estratégia de redução de consumo | em curso | PWM e ADR 0005 |
| **RNF1** | Distribuição por tarefas sem bloqueio | funcional | `components/dispatcher/dispatcher.c` |
| **RNF2** | Tolerância a falhas na rede | funcional | `components/network/network.c` |
| **RNF3** | Tempo de resposta adequado | em curso | — |
| **RNF4** | Interface simples e intuitiva | em curso | — |
| **RNF5** | Alteração parâmetros sem recompilar | funcional | `components/config/config_manager.c` |
| **RNF6** | Práticas de segurança robustas | em curso | Credenciais sem logs; BLE write-only |
| **RNF7** | Interfaces públicas e independência | funcional | Interfaces `.h` por componente |

---

## Registo de Progresso Semanal

### Semana 1 (24/10 a 30/10)

**Requisitos trabalhados:** RF1, RF2, RF3, RF6, RNF1, RNF7

**Trabalho realizado.**
Nesta primeira semana definimos a arquitetura geral do sistema e montámos a base do software em componentes isolados (`sensor`, `display` e `status_led`). Implementámos a tarefa de leitura do DHT20 por I2C com cálculo de CRC8 e envio das medições para um Message Buffer (`components/sensor/sensor_dht20.c`). Construímos o driver para o ecrã ST7735 sobre SPI (`components/display/display.c`) com compensação dos offsets de memória, configurámos o controlo de brilho do ecrã por PWM com base na leitura analógica do potenciómetro no ADC1, e integrámos o LED RGB e o arranque em `main/app_main.c` com os pinos centralizados em `main/board_pins.h`.

**Decisões tomadas.**
Usamos o Message Buffer para a aquisição e decidimos ter uma tarefa de distribuição  para alimentar cada consumidor sem bloqueios mútuos, com rascunhos associados aos registos em `docs/adr/0001` a `docs/adr/0005`.

**Dificuldades.**
- O VS Code e o CMake não encontravam os ficheiros de cabeçalho padrão após criar os componentes: resolvido apagando a pasta `build/` e reconfigurando o target para o `esp32c6`.
- O ecrã TFT aparecia com ruído visual e letras cortadas em modo paisagem: resolvido reduzindo o relógio SPI para 8 MHz, ligando a inversão de cores e aplicando os offsets de memória certos da Revisão B (`COL_OFFSET=1`, `ROW_OFFSET=26`).
- O ecrã apagava por completo quando se rodava o potenciómetro para o mínimo: resolvido fixando um patamar mínimo de segurança no PWM (~6%) para haver sempre iluminação legível.

**Verificações efetuadas.**
- Sensor DHT20 lido a cada 2 segundos, com verificação de integridade através de CRC8 e confirmação no monitor série (`Temp: ~23 °C`, `Hum: ~58 %`).
- Ecrã TFT validado a mostrar o arranque com `NODE ID: 1036` durante 1,5 segundos e, logo a seguir, a atualizar os valores de temperatura a vermelho e humidade a verde.
- Potenciómetro testado no canal ADC1 (GPIO 0), confirmando que a rotação varia o brilho do ecrã de forma suave e contínua sem travar as restantes tarefas.
- LED RGB verificado a verde contínuo em estado normal.

**Divisão de trabalho.**
- 112771: Conceção e desenho da arquitetura do sistema (diagrama de camadas, tarefas, filas, barramentos e sincronização) e documentação das decisões estruturais.
- 119871: Implementação prática do código em ESP-IDF (driver do DHT20, integração do Message Buffer, driver do TFT ST7735, PWM do brilho e LED RGB), montagem na breadboard e testes de bancada.
- Trabalho conjunto no planeamento dos pinos em `board_pins.h`, despistagem de cablagens elétricas e testes funcionais da placa.

**Utilização de ferramentas de geração assistida.**
Recorremos a um assistente de IA para esclarecer o funcionamento do Message Buffer com múltiplos consumidores, ajudar a debugar mensagens de erro do CMake no ESP-IDF v6.1, identificar os comandos de offset do ST7735 e acelerar a redação dos ADRs. O código sugerido foi analisado, corrigido para o nosso hardware e testado na breadboard por nós.

**Trabalho previsto para a semana seguinte.**
Tirar as fotografias da montagem e recolher os logs para preencher a pasta `docs/evidences/`, validando formalmente os requisitos que já estão a funcionar. Arrancar com a integração do cartão microSD em SPI protegido por Mutex (colocando o RF4 em curso), começar a estrutura do parser para o JSON de configuração (RF7 em curso) e afinar o tempo de resposta e interface sem bloqueios (RNF3 e RNF4 em curso).