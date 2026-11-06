# EcoNode — Nó de Monitorização Ambiental Autónomo
**Turma:** P3 | **Grupo:** 4  
**Estudantes:** 112771 e 119871  
**Node ID:** 1036 | **Tópico Base:** `econode/1036/` | **UUID Base:** `E0C0DE00-0000-4000-8000-00000000040C`

---

## Tabela de Estado dos Requisitos

| Req. | Descrição abreviada | Estado | Evidência de validação |
| :--- | :--- | :--- | :--- |
| **RF1** | Aquisição periódica DHT20 | validado | [docs/evidences/RF1/](docs/evidences/RF1-RF2/) |
| **RF2** | Visualização no TFT | validado | [docs/evidences/RF2/](docs/evidences/RF1-RF2/) |
| **RF3** | Indicação de estado por LED RGB | validado | [docs/evidences/RF3/](docs/evidences/RF3/) |
| **RF4** | Registo no microSD e log | validado | [docs/evidences/RF4/](docs/evidences/RF4/) |
| **RF5** | Publicação telemetria remota | não iniciado | — |
| **RF6** | Controlo de brilho por potenciómetro | validado | [docs/evidences/RF6/](docs/evidences/RF6/) | 
| **RF7** | Leitura de configurações em JSON | funcional | — |
| **RF8** | GATT Server BLE (Sensing Service) | não iniciado | — |
| **RF9** | GATT proprietário de configuração | não iniciado | — |
| **RF10** | Provisionamento em campo BLE | não iniciado | — |
| **RF11** | Estratégia de redução de consumo | não iniciado | — |
| **RNF1** | Distribuição por tarefas sem bloqueio | funcional | — |
| **RNF2** | Tolerância a falhas na rede | funcional | — |
| **RNF3** | Tempo de resposta adequado | em curso | — |
| **RNF4** | Interface simples e intuitiva | funcional | — |
| **RNF5** | Alteração parâmetros sem recompilar | funcional | — |
| **RNF6** | Práticas de segurança robustas | em curso | — |
| **RNF7** | Interfaces públicas e independência | funcional | — |

---

## Registo de Progresso Semanal

### Semana 1 (24/10 a 30/10)

**Requisitos trabalhados:** RF1, RF2, RF3, RF6, RNF1, RNF7

**Trabalho realizado.**
Nesta primeira semana definimos a arquitetura geral do sistema e montámos a base do software em componentes isolados (`sensor`, `display` e `status_led`). Implementámos a tarefa de leitura do DHT20 por I2C com cálculo de CRC8 e envio das medições para um Message Buffer (`components/sensor/sensor_dht20.c`). Construímos o driver para o ecrã ST7735 sobre SPI (`components/display/display.c`) com compensação dos offsets de memória, configurámos o controlo de brilho do ecrã por PWM com base na leitura analógica do potenciómetro no ADC1, e integrámos o LED RGB e o arranque em `main/app_main.c` com os pinos centralizados em `main/board_pins.h`.

**Decisões tomadas.**
Usamos o Message Buffer para a aquisição e decidimos ter uma tarefa de distribuição para alimentar cada consumidor sem bloqueios mútuos, com rascunhos associados aos registos em `docs/adr/0001` a `docs/adr/0005`.

**Dificuldades.**
- O VS Code e o CMake não encontravam os ficheiros de cabeçalho padrão após criar os componentes: resolvido apagando a pasta `build/` e reconfigurando o target para o `esp32c6`.
- O ecrã TFT aparecia com ruído visual e letras cortadas em modo paisagem: resolvido reduzindo o relógio SPI para 8 MHz, ligando a inversão de cores e aplicando os offsets de memória certos da Revisão B (`COL_OFFSET=1`, `ROW_OFFSET=26`).
- O ecrã apagava por completo quando se rodava o potenciómetro para o mínimo: resolvido fixando um patamar mínimo de (~6%) para haver sempre iluminação legível.

**Verificações efetuadas.**
- Sensor DHT20 lido a cada 2 segundos, com verificação de integridade através de CRC8 e confirmação no monitor série (`Temp: x°C`, `Hum: y %`).
- Ecrã TFT validado a mostrar o arranque com `NODE ID: 1036` durante 1.5 segundos e, logo a seguir, a atualizar os valores de temperatura a vermelho e humidade a verde.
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

---

### Semana 2 (31/10 a 06/11)

**Requisitos trabalhados:** RF1, RF2, RF3, RF4, RF6, RF7, RNF1, RNF2, RNF4, RNF5, RNF7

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