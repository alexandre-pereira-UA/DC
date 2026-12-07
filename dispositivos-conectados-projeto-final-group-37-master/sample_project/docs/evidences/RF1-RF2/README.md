# Evidências — RF1 (aquisição DHT20) e RF2 (visualização no TFT)

> Esta pasta também evidencia o **RNF1** (as tarefas não se bloqueiam:
> sem sensor, sem ecrã ou sem cartão, o resto continua a funcionar) e o **RNF4** (interface simples no TFT).

O DHT20 é lido por I2C pela tarefa do sensor a cada `sampling_period`; cada leitura vai para um
Message Buffer e é distribuída ao ecrã, ao cartão, ao BLE e à telemetria (ADR 0001, ADR 0006).
A presença do sensor é verificada a cada 10 s (`i2c_master_probe` ao endereço 0x38), independentemente
do período de amostragem.

## Ficheiros
| Ficheiro | Requisito | O que mostra |
|---|---|---|
| [`Temp_Hum_TFT.jpeg`](Temp_Hum_TFT.jpeg) | RF2, RNF4 | Ecrã com temperatura, humidade e barra de estado |
| [`Visualization_Data.jpeg`](Visualization_Data.jpeg) | RF1, RF2 | Leituras no ecrã a acompanhar as do monitor |
| [`DHT20.mp4`](DHT20.mp4) | RF1, RF2, RNF1 | Sensor desligado e ligado com o nó a correr: `T/H ERR` a vermelho e recuperação sem reiniciar |
| [`Error-DHT20.png`](Error-DHT20.png) | RF1 | Monitor: `Health check: DHT20 not responding` → 10 s depois `DHT20 back` → leitura seguinte normal (`seq=20864`) |
| [`SD-Out-In.png`](SD-Out-In.png) | RF1, RNF1 | Monitor: cartão retirado (`microSD lost`), tentativas de remontagem e cartão de volta (`Queue open`); a leitura e o envio continuam (`seq 20861` gravado e entregue) |
| [`Start-NoSDCard.mp4`](Start-NoSDCard.mp4) | RNF1 | Arranque sem cartão: o nó lê o sensor e atualiza o ecrã na mesma |
| [`NoTFT.mp4`](NoTFT.mp4) | RNF1 | Funcionamento sem o ecrã ligado: a amostragem e o envio continuam |

## Teste 1 — Arrancar sem o DHT20 e ligá-lo depois
| Campo | Valor |
|---|---|
| Procedimento | 1. Desligar a linha de dados do DHT20.<br>2. Ligar ou reiniciar a placa.<br>3. Observar o ecrã e o LED.<br>4. Voltar a ligar o sensor com o nó a correr. |
| Resultado | O ecrã mostra `T: ERR` e `H: ERR` a vermelho e o LED fica vermelho. Ao ligar o sensor, em ≤ 10 s o ecrã volta aos valores medidos e o LED a verde, sem reiniciar. |

## Teste 2 — Retirar o sensor com o nó a correr
| Campo | Valor |
|---|---|
| Procedimento | Com o nó a funcionar, desligar o DHT20 e voltar a ligá-lo. |
| Resultado | `Health check: DHT20 not responding (ESP_ERR_NOT_FOUND)`, erro no ecrã e LED vermelho; ao voltar, `Health check: DHT20 back` e as leituras continuam (`Error-DHT20.png`). |

## Teste 3 — Retirar e voltar a pôr o cartão microSD
| Campo | Valor |
|---|---|
| Procedimento | 1. Com o nó a funcionar (`SD:OK`), retirar o cartão.<br>2. Observar o ecrã, o LED e o monitor.<br>3. Voltar a pôr o cartão sem reiniciar. |
| Resultado | A falha é detetada em ≤ 10 s (`microSD not responding` → `microSD lost`); o ecrã passa a `SD:ERR` e o LED a vermelho. A leitura do sensor e o ecrã continuam. Ao voltar o cartão, é remontado sozinho (`Queue open`), o LED volta a verde e as leituras voltam a ser gravadas e enviadas (`SD-Out-In.png`). |

## Observações
* As mensagens `gpio: conflict found for GPIO[18]` durante as tentativas de remontagem são avisos do driver ao reconfigurar o SPI partilhado; não afetam o funcionamento.
* Retirar apenas o VCC do DHT20 não é detetável: o sensor continua alimentado pelas resistências de *pull-up* do I2C e responde.
