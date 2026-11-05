# Evidências de validação

## Evidência
* Imagens (`Readings_Files.jpeg`) / (`Readings.jpeg`) / (`logs.jpeg`) / (`logs.jpeg`).

## Modelo de teste (Registo de Telemetria e Auditoria no Cartão microSD)
| Campo | Valor |
|---|---|
| Teste | Persistência de leituras ambientais e log de operações em ficheiros no microSD. |
| Procedimento | 1. Inserir cartão microSD (FAT32) na ranhura do nó de monitorização.<br>2. Ligar o dispositivo e permitir a execução contínua durante vários ciclos de amostragem.<br>3. Desligar o nó, retirar o cartão microSD e inspecionar os ficheiros gerados no PC. |
| Resultado obtido 1 | Criação autónoma dos ficheiros `readings.csv` e `audit.log` no ponto de montagem do cartão (`/sdcard`). |
| Resultado obtido 2 | O ficheiro `readings.csv` regista cada medição periodicamente, incluindo a coluna obrigatória `format_version`, timestamp em ms, contador e grandezas físicas. |
| Resultado obtido 3 | O ficheiro `audit.log` regista os eventos de arranque e transições de estado do sistema com timestamp, severidade (`INFO`/`WARN`/`ERROR`) e código numérico. |
| Resultado obtido 4 | Verificação de conformidade com o RNF6: ausência total de credenciais Wi-Fi ou dados sensíveis em claro no ficheiro de log. |

## Observações

* **Versão de formato obrigatória (Pág. 4 do PDF):** Ambos os ficheiros cumprem a especificação do guião ao incluírem o campo `format_version` logo no início de cada registo, garantindo retrocompatibilidade para futuros *parsers*.
* **Concorrência e proteção do barramento SPI (ADR 0002):** As operações de abertura, escrita e fecho (`fopen`/`fputs`/`fclose`) no cartão decorrem de forma segura sem colidir com as transmissões do ecrã TFT ST7735, graças ao mecanismo de arbitragem por Mutex (`s_spi_mutex`).
* **Desacoplamento por filas (RNF1 / ADR 0003):** O armazenamento opera de forma assíncrona através da `storage_task`, drenando as amostras da fila `storage` e as mensagens da fila `oplog`, evitando qualquer atraso ou bloqueio sobre a cadência da tarefa do sensor.