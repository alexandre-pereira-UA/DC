# Evidências de validação

## Evidência
* Vídeo curto do comportamento (`Colors_LED.mp4`).

## Modelo de teste (Arrancar sem o DHT20 ligado e ligá-lo depois)
| Campo | Valor |
|---|---|
| Teste | Arrancar sem o DHT20 ligado e ligá-lo depois. |
| Requisitos associados | RF1, RF2, RF3, RNF1, RNF2 |
| Procedimento | 1. Desconectar a linha de dados do DHT20 na breadboard.<br>2. Ligar a alimentação / fazer reset à placa.<br>3. Observar a sinalização no ecrã e LED.<br>4. Reconectar o sensor com o sistema em funcionamento contínuo. |
| Resultado obtido 1 | No ecrã TFT surge a indicação "T: ERR" e "H: ERR" a vermelho na área de medição. |
| Resultado obtido 2 | O LED RGB fixa-se a vermelho permanente após a sequência de arranque. |
| Resultado obtido 3 | Ao reconectar o sensor, o ecrã TFT volta automaticamente a apresentar os valores medidos reais e o estado da barra superior. |
| Resultado obtido 4 | O LED RGB transita de forma autónoma para verde (estado normal), sem necessidade de reiniciar o nó. |

## Observações

* **Auto-teste de arranque:** No primeiro segundo após a inicialização (`app_main`), o sistema executa um auto-teste automático ao LED RGB (`status_led_selftest`), percorrendo sequencialmente as 4 cores de funcionamento do sistema: **Verde**, **Amarelo**, **Azul** e **Vermelho**. 
* **Sinalização do erro real:** Apenas após a conclusão do auto-teste (~1.6 s) é que a máquina de estados assume o estado real do nó, fixando o LED a **Vermelho** devido à ausência de resposta do sensor DHT20 no barramento I2C (`SYS_STATUS_SENSOR_ERROR`).
* **Recuperação:** Ao voltarmos a ligar o DHT20, o LED fica verde e volta a aparecer o T e H