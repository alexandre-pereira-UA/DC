# Evidências de validação

## Evidência
* Vídeo curto do comportamento (`ErrWithoutSensor.mp4`) / (`In_Out_SDcard.mp4`).
* Imagens (`Visualization_Data.jpeg`) / (`Temp_Hum_TFT.jpeg`).

## Modelo de teste (Arrancar sem o DHT20 ligado e ligá-lo depois)
| Campo | Valor |
|---|---|
| Teste | Arrancar sem o DHT20 ligado e ligá-lo depois. |
| Procedimento | 1. Desconectar a linha de dados do DHT20 na breadboard.<br>2. Ligar a alimentação / fazer reset à placa.<br>3. Observar a sinalização no ecrã e LED.<br>4. Reconectar o sensor com o sistema em funcionamento contínuo. |
| Resultado obtido 1 | No ecrã TFT surge a indicação "T: ERR" e "H: ERR" a vermelho na área de medição. |
| Resultado obtido 2 | O LED RGB fixa-se a vermelho permanente após a sequência de arranque. |
| Resultado obtido 3 | Ao reconectar o sensor, o ecrã TFT volta automaticamente a apresentar os valores medidos reais e o estado da barra superior. |
| Resultado obtido 4 | O LED RGB transita de forma autónoma para verde (estado normal), sem necessidade de reiniciar o nó. |

## Modelo de teste (Retirar e recolocar o cartão SD)
| Campo | Valor |
|---|---|
| Teste | Com o programa a correr, retirar o cartão SD e voltar a recolocá-lo |
| Procedimento | 1. Com o sistema em funcionamento normal (LED a verde, ecrã com "SD:OK" e dados a gravar), retirar o cartão microSD da ranhura.<br>2. Observar a sinalização no LED e na barra superior do ecrã TFT.<br>3. Verificar se as leituras de temperatura e humidade continuam ativas.<br>4. Voltar a introduzir o cartão microSD na ranhura sem reiniciar a placa. |
| Resultado obtido 1 | Ao retirar o cartão, a escrita é suspensa de forma segura e a barra do ecrã TFT muda de "SD:OK" para "SD:ERR" a vermelho. |
| Resultado obtido 2 | O LED RGB comuta de verde para vermelho (sinalização de erro `SYS_STATUS_SD_ERROR`). |
| Resultado obtido 3 | O nó continua a adquirir do sensor e a atualizar os valores no ecrã TFT sem qualquer bloqueio do microcontrolador  |
| Resultado obtido 4 | Ao reinserir o cartão microSD, o sistema remonta o sistema de ficheiros automaticamente, o LED volta a verde, o ecrã retorna a "SD:OK" e a gravação em CSV é retomada sem necessidade de reset. |