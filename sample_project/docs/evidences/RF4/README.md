# Evidências de validação

## Evidência
* Imagens (`Readings_Files.jpeg`) / (`Readings.jpeg`) / (`logs.jpeg`) / (`logs.jpeg`).

## Modelo de teste (Registo de Telemetria e Auditoria no Cartão microSD)
| Campo | Valor |
|---|---|
| Teste | Persistência de leituras ambientais e log de operações em ficheiros no microSD. |
| Procedimento | 1. Inserir cartão microSD na ranhura do nó de monitorização.<br>2. Ligar o dispositivo e permitir a execução contínua durante vários ciclos de amostragem.<br>3. Desligar o nó, retirar o cartão microSD e inspecionar os ficheiros gerados no PC. |
| Resultado obtido 1 | Criação autónoma dos ficheiros `readings.csv` e `audit.log` no ponto de montagem do cartão (`/sdcard`). |
| Resultado obtido 2 | O ficheiro `readings.csv` regista cada medição periodicamente, incluindo a coluna obrigatória `format_version`, timestamp em ms, contador e grandezas físicas. |
| Resultado obtido 3 | O ficheiro `audit.log` regista os eventos de arranque e transições de estado do sistema com timestamp, severidade (`INFO`/`WARN`/`ERROR`) e código numérico. |


## Observações
