# Evidências — RF5', RF12, RF13, RF15 (e RF7' rollback)

> Esta pasta também evidencia o **RNF2** (perda e retoma da rede/servidor sem perder leituras: `Desl_Rec.mp4`, `CoAP/ServerDown-Reconect.png`), o **RNF5** (troca de transporte e de configuração sem recompilar, Teste 4) e o **RNF6** (CoAPS cifrado; eco sem segredos, Teste 3).

Telemetria com entrega confirmada sobre quatro transportes escolhidos pelo URI do `config.json`:
`mqtt://`, `ws://` (MQTT sobre WebSocket), `coap://` e `coaps://` (DTLS-PSK). A lógica de entrega
é comum (`telemetry.c`, janela de 4 registos, ack cumulativo, cursor no SD); cada transporte
implementa `transport.h` (ADR 0017, ADR 0018).

Ambiente de teste: hotspot 2,4 GHz, portátil com Mosquitto local (`tools/local.conf`, 1883 e 9001/WS),
servidor CoAP/CoAPS em Python (`tools/coap_server.py`, 5683 e 5684), *MQTTX* e Wireshark.

## Ficheiros

| Ficheiro | Requisito | O que mostra |
|---|---|---|
| [`MQTT/Subscrition_Broker_MQTTX.png`](MQTT/Subscrition_Broker_MQTTX.png) | RF5' | Broker: o MQTTX liga-se e subscreve `econode/1036/data` com QoS 1 |
| [`MQTT/Broker-Publish-Puback.png`](MQTT/Broker-Publish-Puback.png) | RF5' | Broker: cada `PUBLISH` do nó (QoS 1) recebe `PUBACK` |
| [`MQTT/MQTTSend.png`](MQTT/MQTTSend.png) | RF5', RF17, RF18 | Nó: envio do atraso (`pending` a descer até 0) e depois uma leitura por período, cada uma só "entregue" com o PUBACK |
| [`MQTT/MQTTX.png`](MQTT/MQTTX.png) | RF5' | Payload JSON: `format_version`, `node_id`, `seq`, `pending`, `uptime_ms`, `utc_ms`, `utc` (ISO 8601), `temp_c`, `hum_pct` |
| [`MQTT/WiresharkMQTT.pcapng`](MQTT/WiresharkMQTT.pcapng) | RF5' | Captura Wireshark: PUBLISH QoS 1 e PUBACK |
| [`MQTT/CoAPs-MQTT-URI.png`](MQTT/CoAPs-MQTT-URI.png) | RF13, RF7' | URI alterado por BLE (CoAPS → MQTT): período de teste de 60 s, `New network config confirmed`, pendentes enviados por MQTT |
| [`Desl_Rec.mp4`](Desl_Rec.mp4) | RF5', RNF2 | Perda e retoma da ligação sem perder leituras |
| [`Trans_Dados.mp4`](Trans_Dados.mp4) | RF5', RF3 | Envio em funcionamento normal (LED amarelo em cada transmissão) |
| [`WIFI_NO.jpeg`](WIFI_NO.jpeg) | RF5', RNF2, RNF4 | Ecrã sem Wi-Fi: o nó continua a ler e a guardar |
| [`WIFI_SRV.jpeg`](WIFI_SRV.jpeg) | RF5', RNF4 | Ecrã com `SRV`: ligado ao servidor de telemetria |
| [`PassKey.jpeg`](PassKey.jpeg) | RF13, RF9' | Passkey no ecrã ao emparelhar para mudar o URI por BLE |
| [`CoAP/Send-Pending-viaCoAP.png`](CoAP/Send-Pending-viaCoAP.png) | RF12, RF17 | Envio CON em janela de 4; `Delivered up to seq …` só com o ACK 2.04 |
| [`CoAP/Con-Sem-ACK-Resend.png`](CoAP/Con-Sem-ACK-Resend.png) | RF12 | Servidor parado: `give up after 4 attempts` (ACK_TIMEOUT 2 s, MAX_RETRANSMIT 4) e reenvio a partir do cursor |
| [`CoAP/ServerDown-Reconect.png`](CoAP/ServerDown-Reconect.png) | RF12, RNF2 | Perda do servidor, sessão retomada 10 s depois e reenvio dos mesmos `seq` |
| [`CoAP/Server-CoAP.png`](CoAP/Server-CoAP.png) | RF12, RF7', RNF6 | Servidor: registos repetidos assinalados (`resent after a lost ACK…`) e eco da configuração sem segredos (`wifi_pass_set`, `coap_psk_set`) |
| [`CoAP/Server-Seq-Jump.png`](CoAP/Server-Seq-Jump.png) | RF12, RF4' | Servidor: salto de `seq` (blocos de 64 em NVS após reinício) e registos antes do SNTP com `utc=None` |
| [`CoAP/MQTT-COAP-Pending.png`](CoAP/MQTT-COAP-Pending.png) | RF13 | MQTT → CoAP: o transporte MQTT para, o CoAP arranca e continua a partir do cursor |
| [`CoAP/WiresharkCoap.pcapng`](CoAP/WiresharkCoap.pcapng) | RF12 | Captura Wireshark: CON/ACK em `/econode/1036/data` |
| [`CoAPs/CoAPs-URI-Session-DTLS-PSK.png`](CoAPs/CoAPs-URI-Session-DTLS-PSK.png) | RF15 | Sessão `CoAPS (DTLS-PSK)` para a porta 5684 |
| [`CoAPs/MQTT-CoAPs.png`](CoAPs/MQTT-CoAPs.png) / [`CoAPs/MQTT-COAPs.mp4`](CoAPs/MQTT-COAPs.mp4) | RF13, RF15 | MQTT → `coaps://`: sessão DTLS-PSK sem recompilar |
| [`CoAPs/Server-CoAP-CoAPs.png`](CoAPs/Server-CoAP-CoAPs.png) | RF7' | Eco recebido no servidor com `"last_change": {"source":"rollback","result":"rolled_back"}` |
| [`CoAPs/WireSharkCoaps.pcapng`](CoAPs/WireSharkCoaps.pcapng) | RF15, RNF6 | Captura Wireshark: handshake DTLS e registos *Application Data* cifrados |
| [`WS/WS-Send.png`](WS/WS-Send.png) | RF5' (WS) | Envio por `ws://` com confirmação |
| [`WS/Server-Puback-Publish.png`](WS/Server-Puback-Publish.png) | RF5' (WS) | Broker: PUBLISH/PUBACK recebidos pelo listener WebSocket |
| [`WS/CoAPs-WS.png`](WS/CoAPs-WS.png) / [`WS/COAP-WS.mp4`](WS/COAP-WS.mp4) | RF13, RF5' (WS) | Troca para `ws://`: `Telemetry over MQTT/WS (… records pending)` |

## Teste 1 — RF5': entrega confirmada por MQTT (e WS)
| Campo | Valor |
|---|---|
| Procedimento | 1. `telemetry_uri` = `mqtt://<IP do portátil>` (ou `ws://…:9001`), Mosquitto local com `local.conf`.<br>2. Subscrever `econode/1036/data` no MQTTX.<br>3. Observar o monitor, o broker e o MQTTX. |
| Resultado | Cada leitura é publicada com QoS 1 e só é dada como entregue com o PUBACK; o cursor avança e `pending` desce até 0. O payload segue o formato v3 com `utc` em ISO 8601. |
| WebSocket | `ws://` usa o mesmo cliente MQTT sobre um transporte WebSocket: a lógica de entrega (QoS 1 + PUBACK) é igual. Validado com a troca CoAP → WS (`WS/CoAPs-WS.png`) e nas medições do RNF8, feitas com `ws://test.mosquitto.org:8080`. |

## Teste 2 — RF12: CoAP com CON/ACK
| Campo | Valor |
|---|---|
| Procedimento | `telemetry_uri` = `coap://<IP do portátil>`; `python tools/coap_server.py`. Parar e voltar a arrancar o servidor a meio. |
| Resultado | POST confirmável (CON) para `/econode/1036/data`; só o ACK 2.04 conta como entrega. Sem resposta, a libcoap desiste ao fim de 4 tentativas, o registo continua pendente e é reenviado na sessão seguinte (10 s depois). O servidor assinala os duplicados pelo `seq` (garantia *at-least-once*). |

## Teste 3 — RF15: CoAPS com DTLS-PSK
| Campo | Valor |
|---|---|
| Procedimento | `telemetry_uri` = `coaps://<IP do portátil>`, `coap_psk_identity` e `coap_psk_key` no `config.json`; `py -3.12 tools/coap_server.py --key <PSK>`. |
| Resultado | Sessão DTLS-PSK na porta 5684; no Wireshark o conteúdo aparece só como *Application Data* cifrado. A PSK não aparece no eco (`coap_psk_set: true`) nem nos logs. |

## Teste 4 — RF13: troca de transporte só pelo URI, com a placa a correr
| Campo | Valor |
|---|---|
| Procedimento | Mudar o `telemetry_uri` por BLE (nRF Connect, característica 4 + aplicar) ou pela telemetria, entre `mqtt://`, `ws://`, `coap://` e `coaps://`. |
| Resultado | O transporte atual é parado e o novo arranca sem reinício nem recompilação; os pendentes continuam a ser enviados a partir do cursor, sem perdas nem reordenação. A nova configuração de rede fica 60 s em teste e só é confirmada quando o servidor responde (RF7'). |

## Teste 5 — RF7': reversão automática
| Campo | Valor |
|---|---|
| Procedimento | Aplicar um URI para um servidor que não está a correr (`coaps://` sem o servidor DTLS). |
| Resultado | Ao fim de 60 s sem servidor, a configuração de rede anterior é reposta (`Config changed by rollback`) e o eco reporta `rolled_back` com o motivo. |

## Registos no `audit.log`
Formato de cada linha: `format_version,uptime_ms,utc_ms,nível,código,"mensagem"`.

| Código | Mensagem | Quando aparece nestes testes |
|---|---|---|
| 4000 | `Telemetry server connected` | Ligação ao broker ou sessão CoAP/CoAPS estabelecida |
| 4001 | `Telemetry server disconnected` | Broker/servidor parado, CON sem ACK, troca de transporte |
| 5000 | `Wi-Fi connected and IPv4 acquired` | Hotspot ligado |
| 5002 | `Wi-Fi disconnected. Reconnecting...` | Hotspot desligado |
| 7005 | `Remote config applied` | URI alterado pela telemetria |
| 7007 | `New network config: 60 s trial` | Novo URI ou rede em período de teste |
| 7008 | `Network config confirmed` | Servidor alcançado dentro dos 60 s |
| 7009 | `Network config rolled back` | 60 s sem servidor: reposição da configuração anterior |