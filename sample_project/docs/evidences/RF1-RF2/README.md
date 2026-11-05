# Evidências de validação

## Evidência
* Vídeo curto do comportamento (`ErrWithoutSensor.mp4`).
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

