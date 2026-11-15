# Evidências de validação — RF5

## Evidências
* Imagens (`MQTT.jpeg`) / (`WIFI_NO.jpeg`) / (`WIFI_SRV.jpeg`) / (`recconect.txt`).
* Vídeo curto do comportamento (`Trans_Dados.mp4`) / (`Desl_Rec.mp4`).

## Teste 1: Publicação Periódica e Visualização em Tempo Real
| Campo | Valor |
|---|---|
| Teste | Ligação ao ponto de acesso Wi-Fi, conexão ao broker MQTT via URI do `config.json` e receção em tempo real. |
| Procedimento | 1. Configurar no `config.json` o URI (`mqtt://broker.hivemq.com:1883`) e as credenciais do hotspot (2.4 GHz).<br>2. Ligar o ESP32 e aguardar pela obtenção de IP e conexão ao broker.<br>3. Subscrever o tópico `econode/1036/data` no cliente *MQTTX*.<br>4. Observar o ecrã TFT, o LED RGB e as mensagens recebidas no *MQTTX*. |
| Resultado obtido 1 | O nó ligou-se automaticamente ao hotspot e ao broker sem necessidade de recompilar o firmware (RNF5). |
| Resultado obtido 2 | A barra superior do ecrã TFT mudou de `W:OFF` para `W:WF` e finalmente para `W:SRV` ao conectar ao broker. |
| Resultado obtido 3 | A cada 2 segundos, o LED RGB emitiu um pulso amarelo de 300 ms no momento do envio (RF3). |
| Resultado obtido 4 | O *MQTTX* recebeu em tempo real os objetos JSON contendo `format_version`, `node_id`, `timestamp_ms`, `counter`, `temp_c` e `hum_pct`. |

## Teste 2: Tolerância a Falhas de Rede
| Campo | Valor |
|---|---|
| Teste | Perda temporária da ligação Wi-Fi/Internet com o nó em funcionamento e recuperação posterior. |
| Procedimento | 1. Com o sistema a publicar normalmente (`W:SRV`), desligar o hotspot/router.<br>2. Aguardar 15 segundos e observar o comportamento do sensor, cartão SD e BLE.<br>3. Voltar a ligar o hotspot sem reiniciar a placa. |
| Resultado obtido 1 | Ao perder a rede, a barra do TFT atualizou para `W:OFF` e a tarefa de telemetria guardou as amostras em falta no buffer circular em RAM. |
| Resultado obtido 2 | A leitura do DHT20, a visualização no TFT, a gravação contínua no cartão SD e a interface BLE continuaram a funcionar normalmente sem qualquer bloqueio |
| Resultado obtido 3 | Ao religar o hotspot, o `wifi_manager` e o cliente MQTT reconectaram-se sozinhos, o ecrã voltou a `W:SRV` e os dados em espera foram enviados para o broker. |

