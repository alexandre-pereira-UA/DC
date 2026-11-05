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

## Registo de Progresso Semanal

### Semana 1 (24/10 a 30/10)

**Requisitos trabalhados:** RF1, RF2, RF3, RF6, RNF1, RNF7

**Trabalho realizado.**
Conceção da arquitetura de software modular e desenvolvimento da camada de aquisição do sensor DHT20 sobre I2C com validação CRC8 e envio desacoplado para FreeRTOS Message Buffer (`components/sensor/sensor_dht20.c`, `components/sensor/include/sensor_dht20.h`, `components/sensor/include/sensor_data.h`). 

Implementação do driver do ecrã ST7735 (160x80) sobre SPI com correção de offsets para a Revisão B em modo paisagem (`components/display/display.c`, `components/display/include/display.h`). 

Integração do controlo de brilho do ecrã via PWM (LEDC) a 5 kHz comandado pela leitura analógica do potenciómetro no ADC1 OneShot. 

Mapeamento de pinos de hardware centralizado em `main/board_pins.h`, integração do LED RGB WS2812 no GPIO 8 (`components/status_led/status_led.c`) e orquestração do arranque e consumidor em `main/app_main.c`.

**Decisões tomadas.**
Decidida a arquitetura em camadas com distribuição mediada por Message Buffer na aquisição (RF1), separação de barramento SPI via Mutex para partilha entre ecrã e cartão SD, e controlo assíncrono de retroiluminação por PWM. 

A formalização dos registos de decisão na pasta `docs/adr/` (ADRs 0001 a 0003) e a recolha de ficheiros de evidência foram calendarizadas para a Semana 2, focando a Semana 1 na estabilização do hardware e compilação limpa.

**Dificuldades.**
- Configuração do sistema de build no ESP-IDF v6.1 com erros de indexação no IntelliSense: resolvido padronizando os ficheiros `CMakeLists.txt` e executando a reconfiguração do target para `esp32c6`.
- Ecrã TFT apresentou imagem corrompida e desalinhada no modo paisagem: resolvido com a aplicação dos offsets de memória da Revisão B (`COL_OFFSET=1`, `ROW_OFFSET=26`), inversão de cor ativa (`0x21`) e redução da frequência SPI para 8 MHz.
- O ecrã apagava totalmente com o potenciómetro no mínimo: resolvido definindo um limiar mínimo de segurança de PWM (~6%) para manter o ecrã sempre legível.
- Ausência dos registos formais em `docs/adr/` e evidências em `docs/evidences/`: pendente de resolução para a Semana 2.

**Verificações efetuadas.**
- Aquisição periódica do DHT20 testada a cada 2 segundos, com receção no terminal e integridade de dados garantida pelo cálculo de CRC8.
- Inicialização do ecrã ST7735 verificada com sucesso, apresentando o ecrã de boot com `NODE ID: 1036` durante 1.5 segundos e posterior exibição dos valores medidos a vermelho (temperatura) e verde (humidade).
- Controlo analógico de brilho testado no potenciómetro (GPIO 0), confirmando a regulação suave do ciclo de trabalho do PWM (GPIO 10) sem causar bloqueio na tarefa consumidora.

**Divisão de trabalho.**
- 119871: Implementação da tarefa de aquisição do sensor DHT20, verificação do CRC8, integração do FreeRTOS Message Buffer e desenvolvimento do driver do LED de estado WS2812.
- 112771: Desenvolvimento do subsistema gráfico ST7735, calibração dos comandos SPI e offsets de memória, configuração do módulo ADC e modulação PWM para controlo de brilho.
- Trabalho conjunto na definição dos pinos em `board_pins.h`, montagem e despistagem de ligações na breadboard e sincronização da arquitetura de software.

**Utilização de ferramentas de geração assistida.**
Recurso a assistente de IA para suporte na arquitetura FreeRTOS (solução para o leitor único do Message Buffer), depuração das diretivas de build do CMake para o ESP-IDF v6.1, identificação dos comandos de inicialização, offsets do controlador ST7735 Revisão B, escrita dos doc/adr.


**Trabalho previsto para a semana seguinte.**
Implementação do módulo de armazenamento no cartão microSD com sistema de ficheiros FATFS protegido por Mutex SPI (RF4) e início da leitura do ficheiro de configuração JSON (RF7).


**Requisitos Funcionais**
________________________________________________________________________________________________
Req.Func	Descrição abreviada	          	        Estado	    	Evidência de validação
________________________________________________________________________________________________
RF1		    Aquisição periódica DHT20	  	        funcional	
------------------------------------------------------------------------------------------------
RF2		    Visualização no TFT	          	        funcional  
------------------------------------------------------------------------------------------------
RF3		    Indicação de estado por LED RGB	        funcional	
------------------------------------------------------------------------------------------------
RF4		    Registo no microSD e log	            não iniciado	
------------------------------------------------------------------------------------------------
RF5		    Publicação telemetria remota	        não iniciado	
------------------------------------------------------------------------------------------------
RF6		    Controlo de brilho por potenciómetro	funcional	
------------------------------------------------------------------------------------------------
RF7		    Leitura de configurações em JSON	    não iniciado	
------------------------------------------------------------------------------------------------
RF8		    GATT Server BLE (Sensing Service)	    não iniciado	
------------------------------------------------------------------------------------------------
RF9		    GATT proprietário de configuração	    não iniciado	
------------------------------------------------------------------------------------------------
RF10		Provisionamento em campo BLE	        não iniciado	
------------------------------------------------------------------------------------------------
RF11		Estratégia de redução de consumo	    não iniciado	
------------------------------------------------------------------------------------------------

**Requisitos Não Funcionais**
________________________________________________________________________________________________
Req.N.Func	Descrição abreviada	          	            Estado	    	Evidência de validação
________________________________________________________________________________________________
RNF1		Distribuição por tarefas sem bloqueio	    em curso	
________________________________________________________________________________________________
RNF2		Tolerância a falhas na rede		            não iniciado
________________________________________________________________________________________________
RNF3		Tempo de resposta adequado		            não iniciado
________________________________________________________________________________________________
RNF4		Interface simples e intuitiva		        não iniciado
________________________________________________________________________________________________
RNF5		Alteração parâmetros sem recompilar	        não iniciado
________________________________________________________________________________________________
RNF6		Práticas de segurança robustas		        não iniciado
________________________________________________________________________________________________
RNF7		Interfaces públicas e independência	        em curso	
________________________________________________________________________________________________
