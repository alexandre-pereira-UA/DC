# EcoNode — Nó de Monitorização Ambiental Autónomo
**Turma:** P3 | **Grupo:** 4  
**Estudantes:** 112771 e 119871  
**Node ID:** 1036 | **Tópico Base:** `econode/1036/` | **UUID Base:** `E0C0DE00-0000-4000-8000-00000000040C`

---

## Tabela de Estado dos Requisitos

| Req. | Descrição abreviada | Estado | Evidência de validação |
| :--- | :--- | :--- | :--- |
| **RF1** | Aquisição periódica DHT20 | validado | [RF1-RF2](docs/evidences/RF1-RF2/) |
| **RF2** | Visualização no TFT | validado | [RF1-RF2](docs/evidences/RF1-RF2/) |
| **RF3** | Indicação de estado por LED RGB | validado | [RF3-RF10](docs/evidences/RF3-RF10/) |
| **RF4'** | Registo no microSD (fila persistente, UTC, `seq`) e log | validado | [RF4](docs/evidences/RF4/) |
| **RF5'** | Telemetria com entrega confirmada (PUBACK / ACK) | validado | [RF5-RF12-RF13-RF15](docs/evidences/RF5-RF12-RF13-RF15/) |
| **RF6** | Controlo de brilho por potenciómetro | validado | [RF6](docs/evidences/RF6/) |
| **RF7'** | Configuração em execução (validação, gravação atómica, reversão, eco) | validado | [RF7](docs/evidences/RF7/) |
| **RF8** | GATT Server BLE (Environmental Sensing) | validado | [RF8](docs/evidences/RF8/) |
| **RF9'** | GATT de configuração com emparelhamento seguro | validado | [RF9](docs/evidences/RF9/) |
| **RF10** | Provisionamento em campo por BLE | validado | [RF3-RF10](docs/evidences/RF3-RF10/) |
| **RF11** | Estratégia de redução de consumo | validado | [RF11-RNF8](docs/evidences/RF11-RNF8/) |
| **RF12** | Telemetria por CoAP (CON/ACK) | validado | [RF5-RF12-RF13-RF15](docs/evidences/RF5-RF12-RF13-RF15/) |
| **RF13** | Protocolo escolhido só pelo URI, em execução | validado | [RF5-RF12-RF13-RF15](docs/evidences/RF5-RF12-RF13-RF15/) |
| **RF14** | CON/ACK, token, retransmissão, duplicados e recurso observável | validado | [RF14](docs/evidences/RF14/) |
| **RF15** | CoAPS com DTLS-PSK | validado | [RF5-RF12-RF13-RF15](docs/evidences/RF5-RF12-RF13-RF15/) |
| **RF16** | Comparação fundamentada dos protocolos, com medições próprias | em curso | [RF16](docs/evidences/RF16/) |
| **RF17** | Nenhuma leitura se perde por indisponibilidade da rede | validado | [RF17-RF18-RNF2](docs/evidences/RF17-RF18-RNF2/) |
| **RF18** | Número de leituras adquiridas e não confirmadas | validado | [RF17-RF18-RNF2](docs/evidences/RF17-RF18-RNF2/) |
| **RF19** | Nível da bateria (BLE e telemetria) | validado | [RF19](docs/evidences/RF19/) |
| **RNF1** | Código modular, tarefas FreeRTOS sem bloqueio | validado | [RNF1](docs/evidences/RNF1/) · [RF1-RF2](docs/evidences/RF1-RF2/) |
| **RNF2** | Tolerância a falhas de rede | validado | [RF17-RF18-RNF2](docs/evidences/RF17-RF18-RNF2/) · [Desl_Rec.mp4](docs/evidences/RF5-RF12-RF13-RF15/Desl_Rec.mp4) · [RF8](docs/evidences/RF8/) |
| **RNF3** | Tempo de resposta adequado | validado | [RNF3](docs/evidences/RNF3/) |
| **RNF4** | Interface simples e intuitiva | validado | [Temp_Hum_TFT.jpeg](docs/evidences/RF1-RF2/Temp_Hum_TFT.jpeg) · [Colors_LED.mp4](docs/evidences/RF3-RF10/Colors_LED.mp4) · [PassKey.jpeg](docs/evidences/RF9/PassKey.jpeg) |
| **RNF5** | Alteração de parâmetros sem recompilar | validado | [RF7](docs/evidences/RF7/) · [PUT-GET-Config-Applied.png](docs/evidences/RF14/PUT-GET-Config-Applied.png) · [RF19](docs/evidences/RF19/) · [RF13 (Teste 4)](docs/evidences/RF5-RF12-RF13-RF15/) |
| **RNF6'** | Segurança: credenciais e PSK nunca legíveis por nenhuma interface | validado | [RF9](docs/evidences/RF9/) · [PUT-GET-Config-Applied.png](docs/evidences/RF14/PUT-GET-Config-Applied.png) · [WireSharkCoaps.pcapng](docs/evidences/RF5-RF12-RF13-RF15/CoAPs/WireSharkCoaps.pcapng) |
| **RNF7** | Interfaces públicas e independência dos módulos | validado | [RNF7](docs/evidences/RNF7/) |
| **RNF8** | Orçamento energético (≤ 25 % da v1.0) | validado | [RF11-RNF8](docs/evidences/RF11-RNF8/) (18,81 mA = 23,7 % de 79,49 mA) |


---

## Registo de Progresso Semanal

### Semana 1 (24/10 a 30/10)

**Requisitos trabalhados:** RF1, RF2, RF3, RNF1, RNF7

**Trabalho realizado.**
Nesta primeira semana definimos a arquitetura geral do sistema e montámos a base do software em componentes isolados (`sensor`, `display` e `status_led`). Implementámos a tarefa de leitura do DHT20 por I2C com cálculo de CRC8 e envio das medições para um Message Buffer (`components/sensor/sensor_dht20.c`). Construímos o driver para o ecrã ST7735 sobre SPI (`components/display/display.c`) com compensação dos offsets de memória e integrámos o LED RGB e o arranque em `main/app_main.c` com os pinos centralizados em `main/board_pins.h`.

**Decisões tomadas.**
Usamos o Message Buffer para a aquisição e decidimos ter uma tarefa de distribuição para alimentar cada consumidor sem bloqueios mútuos, com rascunhos associados aos registos em `docs/adr/0001` a `docs/adr/0005`.

**Dificuldades.**
- O VS Code e o CMake não encontravam os ficheiros de cabeçalho padrão após criar os componentes: resolvido apagando a pasta `build/` e reconfigurando o target para o `esp32c6`.
- O ecrã TFT aparecia com ruído visual e letras cortadas em modo paisagem: resolvido reduzindo o relógio SPI para 8 MHz, ligando a inversão de cores e aplicando os offsets de memória certos da Revisão B (`COL_OFFSET=1`, `ROW_OFFSET=26`).


**Verificações efetuadas.**
- Sensor DHT20 lido a cada 2 segundos, com verificação de integridade através de CRC8 e confirmação no monitor série (`Temp: x°C`, `Hum: y %`).
- Ecrã TFT validado a mostrar o arranque com `NODE ID: 1036` durante 1.5 segundos e, logo a seguir, a atualizar os valores de temperatura a vermelho e humidade a verde.
- LED RGB verificado a verde contínuo em estado normal.

**Divisão de trabalho.**
- 112771: Conceção e desenho da arquitetura do sistema (diagrama de camadas, tarefas, filas, barramentos e sincronização) e documentação das decisões estruturais.
- 119871: Implementação prática do código em ESP-IDF (driver do DHT20, integração do Message Buffer, driver do TFT ST7735 e LED RGB), montagem na breadboard e testes de bancada.
- Trabalho conjunto no planeamento dos pinos em `board_pins.h`, despistagem de cablagens elétricas e testes funcionais da placa.

**Utilização de ferramentas de geração assistida.**
Recorremos a um assistente de IA para esclarecer o funcionamento do Message Buffer com múltiplos consumidores, ajudar a debugar mensagens de erro do CMake no ESP-IDF v6.1, identificar os comandos de offset do ST7735 e acelerar a redação dos ADRs. O código sugerido foi analisado, corrigido para o nosso hardware e testado na breadboard por nós.

**Trabalho previsto para a semana seguinte.**
Tirar as fotografias da montagem e recolher os logs para preencher a pasta `docs/evidences/`, validando formalmente os requisitos que já estão a funcionar. Arrancar com a integração do cartão microSD em SPI protegido por Mutex (colocando o RF4 em curso), começar a estrutura do parser para o JSON de configuração (RF7 em curso) e afinar o tempo de resposta e interface sem bloqueios (RNF3 e RNF4 em curso).

---

### Semana 2 (31/10 a 06/11)

**Requisitos trabalhados:** RF1, RF2, RF3, RF4, RF7, RNF1, RNF2, RNF4, RNF5, RNF7

**Trabalho realizado.**
Nesta segunda semana colocámos o cartão microSD a funcionar, gravando as medições num ficheiro CSV e os eventos do sistema num log de auditoria separado (`components/storage/storage.c`, `components/oplog/oplog.c`). Desenvolvemos o módulo de configuração para ler o ficheiro JSON no cartão e permitir que o sensor consulte a periodicidade em cada ciclo sem termos de recompilar o código (`components/config/config.c`, `components/sensor/sensor_dht20.c`). Melhorámos o ecrã para mostrar todas as informações obrigatórias no arranque (WIFI, BLE e SD) na qual criámos um aviso na barra superior que indica se o cartão está operacional ou em falha (`components/display/display.c`). 

**Decisões tomadas.**
Implementámos a remontagem automática do cartão microSD para o sistema recuperar sozinho se o cartão for retirado e recolocado sem ser preciso fazer reset à placa.

**Dificuldades.**
- O cálculo do espaço livre no cartão dava erro 88 ao usar a função padrão: mudamos para a função nativa `esp_vfs_fat_info`.
- Ao retirar e recolocar o cartão SD com a placa ligada, o sistema deixava de gravar e exigia reinício manual e não havia compatibilidade entre o build e o flash em termos de versões do projeto. Tivemos de dar debug.

**Verificações efetuadas.**
- Teste de retirar o sensor DHT20 em funcionamento: o ecrã passou a mostrar "T: ERR", o LED acendeu a vermelho e o sistema recuperou automaticamente para verde assim que o sensor foi ligado novamente.
- Teste de retirar e recolocar o cartão microSD : o nó continuou a ler e a mostrar a temperatura no ecrã sem crashar, com o ecrã a avisar "SD:ERR" e o LED a vermelho; ao reinserir o cartão, voltou sozinho a "SD:OK", o LED ficou verde e a gravação no CSV foi retomada.
- Verificação dos ficheiros gerados no cartão microSD através do computador, confirmando a criação do `readings.csv` e do `audit.log` com a versão de formato incluída.


**Divisão de trabalho.**
- 112771: Estruturação dos ficheiros de decisão de arquitetura (ADRs), conceção da gestão de configuração por JSON e documentação das fichas de teste.
- 119871: Programação das tarefas de armazenamento no cartão microSD, implementação da recuperação a quente do SD, calibração dos avisos no ecrã e realização prática dos testes na bancada.
- Trabalho conjunto na resolução de conflitos de compilação na raiz do projeto e registo das fotografias e vídeos de validação.

**Utilização de ferramentas de geração assistida.**
Usámos o Google AI Studio e o Claude para nos ajudar a despistar o erro de leitura de espaço no cartão SD, entender a sequência de reinicialização do cartão por SPI após ser removido e acelerar a redação das fichas de teste. Todo o código e testes foram experimentados e verificados por nós.

**Trabalho previsto para a semana seguinte.**
Iniciar a ligação à rede Wi-Fi e a publicação dos dados de temperatura e humidade num servidor de telemetria através de MQTT ou WebSockets (RF5). Começar a configuração da comunicação Bluetooth Low Energy para visualização dos dados no telemóvel (RF8).

---

### Semana 3 (07/11 a 13/11)

**Requisitos trabalhados:** RF5, RF8, RF3, RF2, RNF1, RNF2, RNF7

**Trabalho realizado.**
Nesta terceira semana implementámos o servidor GATT Bluetooth Low Energy usando a pilha NimBLE para expor o *Environmental Sensing Service* (`0x181A`) com leitura e notificações de temperatura e humidade (`components/ble/ble_gap.c`, `components/ble/ble_ess.c`, `components/ble/ble_task.c`). Integrámos também a ligação à rede Wi-Fi (`components/wifi_manager/wifi_manager.c`) e desenvolvemos o cliente de telemetria remota via MQTT que envia as amostras em JSON e pisca o LED a amarelo em cada transmissão (`components/telemetry/telemetry.c`). Ajustámos a tabela de partições da placa criando `partitions.csv` com 3 MB para o programa, atualizámos o `sdkconfig.defaults` e integrámos tudo no `main/app_main.c`.

**Decisões tomadas.**
Escolhemos a pilha NimBLE em vez do Bluedroid por consumir muito menos memória RAM e Flash, registado em `docs/adr/0007-ble-stack-nimble.md`. Decidimos seguir o formato oficial do Bluetooth SIG para as características do serviço ESS (usando os códigos reservados `0x8000` e `0xFFFF` quando a leitura falha), registado em `docs/adr/0008-ble-ess-representation.md`. Criámos uma tabela de partições personalizada para acomodar o Wi-Fi, Bluetooth e MQTT juntos na memória Flash de 4 MB.

**Dificuldades.**
- O código compilado excedeu o tamanho da partição padrão de 1 MB / 1.5 MB ao juntar Bluetooth, Wi-Fi e MQTT: resolvido criando o ficheiro `partitions.csv` com 3 MB para a aplicação.
- Ocorreu um reinício (*panic*) no arranque devido a chamadas repetidas à inicialização do Wi-Fi antes e depois da leitura do cartão SD: resolvido protegendo o `wifi_manager` contra chamadas duplicadas e acertando a ordem de arranque no `app_main.c`.
- O Wi-Fi não ligava ao hotspot por restrições de WPA2 e banda de 5 GHz, e o cliente MQTT falhava ao arrancar antes de a placa ter IP: resolvido permitindo WPA2/WPA3 (`WIFI_AUTH_OPEN`), configurando o hotspot para 2.4 GHz e fazendo a tarefa de telemetria aguardar pelo Wi-Fi antes de se ligar ao servidor.
- O pulso amarelo no LED (80 ms) era demasiado rápido para a tarefa do LED o apanhar de forma consistente: resolvido aumentando a duração do pulso para 300 ms.

**Verificações efetuadas.**
- Bluetooth testado com o telemóvel na app *nRF Connect*: o dispositivo aparece como `EcoNode-1036`, o ecrã da placa muda de `B:ADV` para `B:CONN` ao conectar e as notificações atualizam automaticamente a temperatura e humidade no telemóvel ao ritmo configurado; ao desligar o cliente, regressa a `B:ADV`.
- Wi-Fi e MQTT testados através do hotspot do telemóvel em 2.4 GHz: o ecrã mostra `W:SRV`, o LED dá um pulso amarelo visível em cada envio e as mensagens JSON chegam em tempo real ao tópico `econode/1036/data` na aplicação *MQTTX*.

**Divisão de trabalho.**
- 112771: Desenvolvimento do módulo `wifi_manager` (gestão da ligação Wi-Fi, reconexão automática e eventos IP), cliente de telemetria MQTT (`components/telemetry/`) e redação dos ADRs 0007, 0008 e 0009.
- 119871: Implementação do servidor BLE NimBLE (`components/ble/`), configuração da tabela de partições `partitions.csv` e testes na bancada.
- Trabalho conjunto na integração final em `main/app_main.c`, despistagem dos erros de arranque do Wi-Fi e recolha das fotos e vídeos para as evidências.

**Utilização de ferramentas de geração assistida.**
Recorremos a IA para ajudar a estruturar os callbacks da pilha NimBLE no ESP-IDF v6.1, perceber o motivo do erro de tamanho de partição e resolver o conflito de arranque do Wi-Fi com o cartão SD. Todo o código foi revisto, adaptado aos nossos módulos e testado por nós na placa e no telemóvel.

**Trabalho previsto para a semana seguinte.**
Desenvolver o serviço GATT proprietário de configuração por Bluetooth (RF9) com os UUIDs do grupo, campo de versão de formato e proteção na característica da palavra-passe. Implementar o modo de provisionamento em campo (RF10) para receber as credenciais de rede pelo telemóvel e guardá-las no cartão microSD.

### Semana 4 (14/11 a 22/11)

**Requisitos trabalhados:** RF1, RF3, RF4 (atualizado), RF5, RF6, RF7(atualizado), RF8, RNF1

**Trabalho realizado.**
Nesta quarta semana criámos a tag `v1.0` e começámos a evolução para a versão 2.0 do enunciado, com a análise de impacto em `docs/analise-impacto.md` e o diagrama de arquitetura v2.0. Por requisito:

- **RF1 (período configurável).** O sensor continua a ler o período do `config.json`, mas agora aplica um novo período de imediato: quando a configuração muda, o módulo `config` publica o evento `CONFIG_CHANGED` e a tarefa do sensor é acordada e reprograma a próxima amostra, sem esperar pelo fim do período antigo, que podia chegar a 3600 s (`components/sensor/sensor_dht20.c`).
- **RF3 (LED de estado).** A tarefa do LED deixou de verificar o estado a cada 100 ms: fica bloqueada até o `system_status` a avisar de uma mudança. Um registo dos bits que estiveram ativos garante que um pulso amarelo de transmissão curto não se perde (`components/status_led/status_led.c`, `components/system_status/system_status.c`).
- **RF4 atualizado (cartão e hora UTC).** Cada amostra passou a ter um número de sequência (`seq`) que continua entre reinícios, guardado na NVS em blocos de 64 (`components/sensor/seq_counter.c`), e a hora UTC obtida por SNTP (`components/timesync/timesync.c`); antes da primeira sincronização fica com o flag `TIME_VALID` a 0. O cartão passou a ser uma fila persistente: segmentos `queue/q000001.csv`, `queue/q000002.csv`, … de 1000 registos de largura fixa e um cursor de entrega (`queue/cursor.dat`) em dois slots com CRC32 (`components/storage/storage_queue.c`). A hora UTC aparece em formato legível, com data, horas, minutos, segundos e milissegundos (por exemplo `2026-11-22T17:56:17.518Z`), nos registos do cartão e na mensagem MQTT, onde o campo `utc` foi acrescentado ao lado do `utc_ms` (`components/telemetry/telemetry.c`). O `audit.log` passou ao formato v2, com UTC e códigos de evento únicos por módulo; o ficheiro antigo é guardado como `audit_v1.log`.
- **RF5 (telemetria, broker público e local).** A placa publica tanto no broker público como num broker Mosquitto local no portátil, seguindo o guião de MQTT (secção 3.4); basta mudar o `telemetry_uri` no `config.json`. Para o broker local criámos `local.conf`, com listeners TCP na porta 1883 e WebSocket na 9001, e `start_broker.ps1`, que para o serviço Mosquitto do Windows, cria a regra da firewall, mostra os IPs do portátil e arranca o broker.
- **RF6 (brilho por potenciómetro).** O controlo de brilho saiu do `display.c` para um componente próprio (`components/backlight/backlight.c`): o potenciómetro é lido com o ADC em modo *oneshot* com calibração por *curve fitting*, e o brilho é aplicado por PWM (LEDC, 5 kHz, 13 bits) no pino LIT do TFT, com filtro EMA e histerese de 100 mV; o período de leitura e o brilho mínimo vêm do `config.json`.
- **RF7 (configuração em JSON).** Cada valor do `config.json` é validado antes de ser aplicado (a versão do ficheiro é verificada primeiro e os valores fora do intervalo são rejeitados e registados no `audit.log` com códigos 7xxx), a gravação é atómica (`config.tmp`, `fsync` e `rename`) e cada alteração é anunciada com o evento `CONFIG_CHANGED` (`components/config/config.c`).
- **RF8 (BLE, Environmental Sensing Service).** O serviço ESS (`0x181A`) mantém a leitura e as notificações de temperatura e humidade; as declarações `extern` entre os ficheiros do BLE foram substituídas por cabeçalhos privados (`components/ble/ble_gap.h`) e foi removida uma declaração sem uso do `ble_ess.h`.
- **RNF1 (código modular, tarefas que não se bloqueiam).** As tarefas consumidoras deixaram de acordar periodicamente para ver se há trabalho: a `storage` e o ecrã esperam numa QueueSet e o LED é avisado pelo `system_status`, por isso nenhuma tarefa ocupa o processador à espera. O brilho passou a componente próprio e os ficheiros internos (`storage_queue.h`, `seq_counter.h`, `ble_gap.h`) ficaram privados a cada componente, expondo só o `.h` público.

**Decisões tomadas.**
Revimos três ADR da v1.0: o `0001` mantém o Message Buffer, mas com a amostra de 32 B e o buffer recalculado para 180 B; o `0003` passa os consumidores para QueueSet; o `0006` acrescenta ao `system_status` *listeners* e um registo dos bits que estiveram ativos. Criámos cinco ADR novos: `0010` (componente `backlight`), `0011` (`CONFIG_CHANGED` como evento), `0012` (cartão como fila persistente em segmentos), `0013` (`seq` em NVS e hora UTC por SNTP) e `0014` (`audit.log` v2). Decidimos guardar a hora no cartão em ISO 8601, e não em milissegundos, para que a data e a hora se leiam diretamente no CSV; o registo passou de 59 B para 70 B (ADR 0012 e 0013).

**Dificuldades.**
- O *merge* das alterações deixou o `storage.c` com código antigo e novo misturado e o `app_main.c` a criar duas vezes o *event loop*, o que punha a placa a reiniciar sem parar: resolvido reescrevendo o `storage.c` e corrigindo a ordem de arranque. No `sensor_dht20.c` também faltavam inicializações, que repusemos.
- O ecrã baixava e subia de brilho em cada transmissão Wi-Fi, porque a queda de tensão da alimentação alterava a leitura do potenciómetro: resolvido com o filtro EMA e a histerese de 100 mV.
- No broker local a placa dava `select() timeout`. Os dois no mesmo hotspot, a firewall do Windows bloqueava o `mosquitto.exe` porque o hotspot era tratado como rede pública. Resolvido ligando os dois ao mesmo hotspot, passando a rede a privada e removendo as regras de bloqueio do Mosquitto.
- A hora em milissegundos desde 1970 não se percebia ao abrir o CSV: passámos a escrevê-la em ISO 8601. Como o registo mudou de tamanho, os segmentos antigos deixaram de ser compatíveis: o `format_version` dos registos passou a 3 e apagámos a pasta `queue` do cartão antes de testar.

**Verificações efetuadas.**
- No monitor série, cada amostra mostra o `seq`, o *uptime*, a hora UTC, os flags, a temperatura e a humidade. O `seq` continua depois de um reinício e o `utc` passa a ter valor depois da sincronização SNTP (`flags=0x03`).
- No *MQTTX*, as mensagens chegam ao tópico `econode/1036/data` com `seq`, `uptime_ms`, `utc_ms` e o campo `utc` legível. O valor `utc_ms` recebido corresponde à hora real do envio.
- No cartão, aparecem `config.json`, `audit.log` e a pasta `queue` com os segmentos `q000001.csv`, …; o `cursor.dat` aparece depois da primeira confirmação do broker.
- Broker local: o Mosquitto arranca com os listeners nas portas 1883 e 9001, e o *MQTTX* liga-se a `127.0.0.1:1883`.
- RF6: rodando o potenciómetro, o brilho do TFT varia de forma contínua e deixou de oscilar durante as transmissões.

**Divisão de trabalho.**
- 112771: RF4 atualizado (número de sequência em NVS, hora UTC por SNTP, fila persistente no cartão e `audit.log` v2), RF3 (LED de estado sem *polling*) e RF8 (cabeçalhos privados no componente BLE).
- 119871: RF1 (aplicação imediata de um novo período), RF5 (publicação no broker público e no broker Mosquitto local) e RF7 (validação e gravação atómica da configuração).
- Trabalho conjunto: análise de impacto (`docs/analise-impacto.md`), atualização do README e no RF6.


**Utilização de ferramentas de geração assistida.**
Recorremos a IA para planear a passagem da v1.0 para a v2.0, rever a análise de impacto e os ADR, perceber os erros do *merge* e despistar a ligação ao broker local, ajudar na revisão dos RF e a ajudar nos ficheiros para o broker público. Todo o código foi revisto, adaptado aos nossos módulos e testado por nós na placa.

**Trabalho previsto para a semana seguinte.**
Implementar o serviço GATT proprietário de configuração por Bluetooth (RF9) e o modo de provisionamento em campo (RF10), para receber as credenciais de rede pelo telemóvel e guardá-las no cartão microSD. Implementar o RF17, para que nenhuma leitura se perca por falta de rede: a telemetria passa a enviar as leituras pendentes guardadas no cartão.

### Semana 5 (23/11 a 27/11)

**Requisitos trabalhados:** RF2, RF3, RF4 (atualizado), RF5 (atualizado), RF9, RF10, RF12, RF13, RF14, RF17, RF18, RNF1, RNF7

**Trabalho realizado.**
Nesta quinta semana a telemetria passou a usar o cartão como fila de entrega e começámos o CoAP. Por requisito:

- **RF5 atualizado, RF17 e RF4 atualizado (entrega confirmada e sem perdas).** A telemetria deixou de receber amostras do dispatcher e de as guardar num anel em RAM: lê as leituras pendentes da fila no cartão (`storage_peek_pending`), do mais antigo para o mais recente. O `storage` acorda a tarefa de telemetria com uma *task notification* usada só como sinal, sem dados e sem *polling*. Até 4 registos são publicados de cada vez e cada um só é dado como entregue quando chega a confirmação (PUBACK com QoS 1); nesse momento `storage_ack_up_to(seq)` faz avançar o cursor no `cursor.dat`, por isso o estado de entrega sobrevive a um reinício. Quando a ligação cai, o que não foi confirmado continua pendente e é reenviado a partir do cursor, por ordem de `seq`. O cliente MQTT é parado quando o Wi-Fi cai e volta a arrancar quando há IP (`components/telemetry/telemetry.c`).
- **RF18 (leituras por confirmar).** O número de pendentes é publicado pelo `storage` no `system_status` sempre que muda (gravação de uma leitura ou confirmação), aparece no ecrã na linha `PEND` e segue em cada mensagem no campo `"pending"`.
- **RF12, RF13 e RF14 (CoAP).** Separámos a telemetria em duas camadas: o `telemetry.c` fica com a lógica de entrega, igual para qualquer protocolo, e cada transporte implementa uma interface comum (`transport.h`): `transport_mqtt.c` (`mqtt://`, `ws://`) e `transport_coap.c` (`coap://`, com a libcoap do componente `espressif/coap`). O transporte é escolhido pelo esquema do URI no `config.json`, sem recompilar. Em CoAP cada leitura vai num POST confirmável (CON) para `/econode/1036/data`, com um token que identifica o registo; só a resposta 2.04 no ACK conta como entrega (parte CoAP do RF5 atualizado). Os parâmetros de retransmissão estão fixados no código (`ACK_TIMEOUT` = 2 s, `MAX_RETRANSMIT` = 4); esgotadas as tentativas, o registo continua pendente e a sessão é retomada 10 s depois. Para testar criámos um servidor CoAP em Python, só com a biblioteca padrão (`tools/coap_server.py`), que responde com o ACK, reconhece CON repetidas pela Message ID e assinala saltos de `seq`.
- **RF9 e RF10 (configuração e provisionamento por BLE).** Integrámos o serviço GATT proprietário de configuração (UUID base do grupo, byte de versão, descritores 0x2901 e palavra-passe só de escrita) e o modo de provisionamento, em que, sem configuração de Wi-Fi válida, o LED pisca a azul e a placa aceita as credenciais pelo telemóvel (`components/ble/ble_config.c`, `ble_gap.c`, `ble_task.c`, `components/wifi_manager/wifi_manager.c`). A configuração de rede é validada e gravada de uma só vez (`config_set_network`, `config_uri_is_supported`).
- **RF2 (guião do TFT).** O ecrã passou ao formato de tabela do guião (`SENSOR | VALUE`, com as linhas `TEMP`, `HUMD` e `PEND`), mantendo a barra de estado com Wi-Fi, BLE e SD no topo. Seguindo a Q4 do guião, só se redesenham as zonas que mudam: cada valor tem a sua célula e só são enviadas as linhas dessa célula, numa transação DMA (`components/display/display.c`).
- **RF3 e RNF1.** Corrigimos a tarefa do LED, que entrava num ciclo sem bloquear quando uma transmissão ficava à espera de confirmação.

**Decisões tomadas.**
Criámos o ADR `0017` (confirmação de entrega e sinalização de pendentes por *task notification*: sinal ≠ dados, janela de 4 registos, cursor só avança sobre confirmações seguidas, garantia *at-least-once* com duplicados reconhecidos pelo `seq`) e o ADR `0018` (interface de transporte e telemetria CoAP). Acrescentámos uma atualização ao ADR `0004` (envio só das faixas do ecrã que mudam) e juntámos os ADR `0015` e `0016` do RF9 e do RF10. Decidimos que toda a libcoap corre numa única tarefa (`coap_io_task`), porque a biblioteca não é segura entre tarefas, e que a libcoap só arranca depois da sincronização SNTP.

**Dificuldades.**
- O ecrã ficava em `T: --` e `H: --`: o ecrã desistia do mutex do SPI ao fim de 100 ms enquanto o cartão gravava com `fsync`, e marcava o valor como mostrado mesmo sem o ter enviado. Resolvido esperando até 1 s e só marcando o valor como mostrado quando o envio corre bem.
- O serviço de configuração não aparecia no *nRF Connect*: do *stash* só tinha entrado o `ble_config.c`; faltava o `ble_gap.c` que regista o serviço e o `ble_task.c` que trata os comandos.
- A compilação do CoAP falhou primeiro por falta do componente (`coap3/coap.h`), resolvido com a dependência `espressif/coap` e `espressif__coap` no `PRIV_REQUIRES`, e depois na ligação (`mbedtls_ssl_cookie_free`), resolvido ativando o DTLS e o PSK no mbedTLS e o cliente CoAP no `menuconfig`.
- O *watchdog* disparava na `status_led_task`: depois do pulso amarelo mínimo, a tarefa esperava 0 *ticks* enquanto havia registos por confirmar. Resolvido esperando sem limite até o `system_status` a avisar.
- Em CoAP a telemetria parava com o LED amarelo fixo: a libcoap mede as retransmissões com o relógio de parede e o salto da sincronização SNTP (de 1970 para 2026) deixava mensagens "por confirmar" para sempre. Resolvido arrancando a libcoap só depois da sincronização, reiniciando-a se a hora chegar mais tarde e com uma proteção que a reinicia se uma CON ficar 120 s sem resposta.
- O servidor CoAP no portátil não recebia nada: a firewall do Windows bloqueava o `python.exe`. Resolvido removendo as regras de bloqueio, abrindo a porta UDP 5683 e passando o hotspot a rede privada.

**Verificações efetuadas.**
- RF17 e RF18 em MQTT: com o hotspot desligado, o número de pendentes subiu no ecrã até 462; ao voltar a rede, desceu até 0 e o *MQTTX* recebeu os `seq` seguidos e por ordem, com o campo `"pending"` a descer de mensagem em mensagem.
- RF5 atualizado: no monitor série cada registo aparece como `Sent seq N … waiting for confirmation` e só depois como `Delivered up to seq N (k pending)`.
- RF4 atualizado: depois de um reinício com registos por confirmar, o arranque regista `Queue open: N pending` e `Boot: seq resumes at …`, e o envio continua a partir do cursor.
- RF12: com `coap://<IP do portátil>:5683` no `config.json`, o servidor CoAP mostra cada leitura recebida e a placa regista a entrega; no servidor aparecem as CON repetidas e os saltos de `seq` assinalados.
- RF2: o ecrã mostra a tabela com temperatura, humidade e pendentes, e só a célula que muda é redesenhada.
- RF9 e RF10: Na aplicação nRF Connect foi possivel alterar os parâmetros. Ao colocar o "wifi_ssid" no "confi_json" o LED Azul começou a alternar com o LED Verde.

**Divisão de trabalho.**
- 112771: RF2, RF17, RF4, RF5
- 119871: RF18, RF12, RF9, RF10
- Trabalho conjunto: Server

**Utilização de ferramentas de geração assistida.**
Recorremos a IA para desenhar a confirmação de entrega e a interface de transporte, perceber a API da libcoap, despistar os erros de compilação e ligação do CoAP, o *watchdog* da tarefa do LED, o bloqueio das retransmissões causado pela sincronização da hora e a firewall do Windows, rever os ADR e ajudar na criação do server CoAP. Todo o código foi revisto, adaptado aos nossos módulos e testado por nós na placa.

**Trabalho previsto para a semana seguinte.**
Completar o RF12 com `coaps://` e o RF15 (DTLS com PSK lida do `config.json`), o RF13 (troca de transporte com a placa a correr, sem perder pendentes) e o RF14 (recurso observável segundo o RFC 7641). Terminar o RF7 atualizado (configuração pelo canal de telemetria, reversão aos 60 s e eco), mostrar a *passkey* no ecrã (RF9 atualizado). Medir o consumo com o PPK2 para o RNF8 e o RF16 e realizar evidências dos RFs.


### Semana 6 (28/11 a __/12)

**Requisitos trabalhados:** RF2, RF4 (atualizado), RF5 (atualizado), RF6, RF7 (atualizado), RF9 (atualizado), RF11, RF12, RF13, RF14, RF15, RF16, RF19, RNF2, RNF6, RNF8

**Trabalho realizado.**
Nesta última semana completámos o CoAP e a configuração remota, tratámos da energia e da bateria, tornámos o nó robusto a falhas de hardware e de rede e fechámos as medições e a documentação. Por requisito:

- **RF12, RF13 e RF15 (CoAP, troca de transporte e CoAPS).** O transporte CoAP passou a aceitar `coaps://`, com sessão DTLS-PSK (identidade e chave lidas do `config.json`), e a configuração recusa um `coaps://` sem PSK. A telemetria troca de transporte com a placa a correr quando o URI ou a PSK mudam: termina o transporte antigo, limpa a janela de envio e arranca o novo; os pendentes continuam no cartão e saem pelo novo protocolo (`components/telemetry/telemetry.c`, `transport_coap.c`).
- **RF12 e RNF2 (deteção do servidor CoAP).** Como o UDP não tem ligação, a placa mostrava o servidor como ligado mesmo sem ele. Passámos a enviar um *ping* CoAP (CON vazia): o servidor responde com RST e só então a placa o dá como ligado; sem resposta, volta a tentar a cada 10 s. O `coap_server.py` passou a responder RST a CON vazias.
- **RF14 (recurso observável).** A placa passou a ser também servidor CoAP: `/econode/1036/data` é observável (RFC 7641, notificações confirmáveis) e `/econode/1036/config` aceita GET e PUT. O dispatcher ganhou uma fila `live` para a leitura mais recente, que não passa pelo cartão. Criámos o `tools/coap_client.py` (`observe`, `get`, `put`).
- **RF7 atualizado (configuração em execução).** A configuração pode ser mudada por MQTT (`config/set`), por CoAP (PUT em `/config`) e por BLE. Os pedidos JSON passam por uma fila e por uma tarefa própria (`config_task`): validação "tudo ou nada", gravação atómica (`config.tmp` → `fsync` → `rename`), evento `CONFIG_CHANGED`, cópia da configuração anterior em `config.bak` com reversão aos 60 s se a rede nova não ligar ao servidor, e eco em `config/state` sem segredos (`components/config/config.c`).
- **RF4 e RF7 (cartão inserido depois do arranque).** Se a placa arrancou sem cartão, ao inseri-lo o `config.json` é lido e aplicado sem reiniciar (código 7010).
- **RF9 atualizado.** A *passkey* aleatória aparece no TFT, só se aceitam LE Secure Connections e as associações ficam guardadas na NVS.
- **RF2 (recuperação do TFT).** O TFT só recebe dados, por isso não se consegue detetar que foi desligado. A cada 10 s o ecrã volta a receber a sequência de inicialização e a imagem inteira (`lcd_refresh`), e recupera sozinho depois de ser desligado e ligado.
- **RF6 (potenciómetro retirado).** Acrescentámos uma resistência de *pull-down* de 100 kΩ no GPIO 0. Três leituras seguidas abaixo de 30 mV são tratadas como potenciómetro retirado e o brilho mantém o último valor válido; volta ao normal acima de 100 mV.
- **RF11 e RNF8 (energia).** Novo componente `power_mgmt`: DFS (40–160 MHz) e *light sleep* automático. Wi-Fi em *modem sleep* (`listen_interval` 20, potência limitada), *advertising* BLE a 3 s, pinos mantidos durante o sono e LED de estado com o brilho a 25 %. Medição final com a PPK2, 180 s, no mesmo cenário nas duas versões: **v1.0 79,49 mA, v2.0 18,81 mA = 23,7 %** (requisito cumprido).
- **RF19 (fonte de alimentação).** Novo componente `power_source`: USB = 100 %, ou bateria simulada que desconta as correntes do estado atual. O nível aparece no *Battery Service* (0x180F), no ecrã e na telemetria. A característica `E0C0DE07` permite mudar a fonte pelo nRF Connect (`1:usb`, `1:simulated` ou JSON).
- **RF16.** Contadores por transporte no `telemetry.c` (bytes por leitura, reenvios, tempo de restabelecimento) e marcador no GPIO 4 para a PPK2. Bytes por leitura dos quatro protocolos medidos no nó e confirmados no Wireshark: MQTT 233 B, WS 243 B, CoAP 242 B, CoAPS 410 B.
- **Documentação.** README de evidências para cada requisito, `tools/README.md` com o uso dos servidores e clientes de teste, diagrama de arquitetura v2.0 atualizado ao código final e relatório final.

**Decisões tomadas.**
Atualizámos os ADR `0003` (fila `live`), `0011` (origens remotas, reversão e eco) e `0018` (CoAPS, troca de transporte, recurso observável). Criámos os ADR `0019` (gestão de energia), `0020` (fonte de alimentação) e `0021` (estatísticas de entrega). Não usámos janelas de Wi-Fi para o RNF8: a meta foi cumprida sem elas e o nó fica sempre contactável (configuração remota e Observe). No TFT, em vez de detetar a falha, reinicializamos periodicamente. Retirámos do diagrama o módulo `security` e o Last Will, que não foram implementados, e assumimos os segredos em claro no cartão como limitação conhecida (RNF6).

**Dificuldades.**
- A libcoap não pode ser usada por várias tarefas: a configuração por CoAP e o Observe tiveram de passar pela `coap_io_task`, através de filas.
- Gravar no cartão dentro do *callback* do NimBLE bloqueava a pilha BLE: as escritas de configuração passaram a ir para uma fila tratada pela `ble_task`.
- O potenciómetro desligado deixava o pino a flutuar e o brilho variava ao acaso: o *pull-down* interno não chegava, resolvido com a resistência externa e o filtro de três leituras.
- A rede do hotspot voltava a ser tratada como pública pelo Windows e a firewall bloqueava o broker e o servidor CoAP: criámos uma tarefa agendada que a passa a privada ao ligar.
- O *handshake* DTLS falhava depois de trocar de hotspot: o IP do portátil tinha mudado e o URI tinha de ser atualizado.
- O teste da escrita atómica da configuração exigiu desligar a placa a meio da gravação para confirmar a recuperação a partir do `config.tmp`.

**Verificações efetuadas.**
- RF9, RF12, RF13, RF15 e RF5: pedido de emparelhamento com *passkey*, reconexão com *bond* sem *passkey*, CoAP e CoAPS no servidor de teste e troca de URI com a placa a correr sem perder pendentes.
- RF14: o `coap_client.py observe` recebe cada leitura nova sem novo pedido.
- RF7 atualizado: configuração inválida recusada por MQTT e CoAPS com o motivo no eco; reversão aos 60 s; recuperação a partir do `config.tmp`.
- RNF8: registos da PPK2 `v1-180s` e `v2-180s`.
- RF16: capturas do Wireshark e resumos do nó.
- Retirar e voltar a pôr o DHT20, o cartão SD, o TFT e o potenciómetro com a placa a correr: todos recuperam sem reinício.
- Todas as evidências estão em `sample_project/docs/evidences/`, uma pasta por requisito.

**Divisão de trabalho.**
- 112771: RF7, RF11, RF14, RF16 RF19, RNF8
- 119871: RF2, RF4, RF6, RF9, RF12, RF13, RF15, RNF2, RNF6
- Trabalho conjunto: relatório final, evidências e preparação da apresentação.

**Utilização de ferramentas de geração assistida.**
Recorremos a IA para perceber a API DTLS-PSK e Observe da libcoap, desenhar a reversão de configuração e a gestão de energia, despistar a deteção do servidor CoAP e a recuperação do TFT e do potenciómetro, rever os ADR, organizar as evidências, atualizar o diagrama de arquitetura e estruturar o relatório. Todo o código foi revisto, adaptado aos nossos módulos e testado por nós na placa.

**Trabalho por concluir.**
Tempos de restabelecimento e energia por leitura do RF16; guardar os segredos cifrados fora do cartão (NVS cifrada com chave no eFuse).