# Evidências — RF16 (comparação dos protocolos de telemetria)

Os quatro transportes partilham a mesma lógica de entrega (janela de 4, confirmação cumulativa, cursor
no cartão). O nó mede em execução, por transporte (ADR 0021):

* **bytes por leitura**: payload e mensagem completa (envio + confirmação, sem IP);
* **fiabilidade**: `delivered`, `sent`, `resent` e `unacked` (envios sem confirmação, que voltam a ser enviados; não são leituras perdidas);
* **restabelecimento**: tempo desde a deteção da perda até à primeira entrega confirmada.

A cada 10 entregas é escrito um resumo no monitor (`[<uri>] summary: …`). Os bytes foram confirmados
com o Wireshark. Ambiente: hotspot 2,4 GHz, portátil com Mosquitto local (1883 e 9001/WS) e
`tools/coap_server.py` (5683 e 5684).

## Resultados

| Protocolo | Payload (B) | Protocolo, estimativa do nó (B) | Medido no Wireshark (B, sem IP) | delivered / sent / resent / unacked |
|---|---|---|---|---|
| MQTT | 204 | 232 | PUBLISH 229 + PUBACK 4 = **233** (+ cabeçalhos TCP e ACKs do TCP) | 10 / 10 / 4 / 0 |
| WS | 205 | 243 | Frame WS 237 (8 WS + 229 MQTT) + PUBACK 6 (2 WS + 4) = **243** (+ TCP) | 10 / 10 / 0 / 0 |
| CoAP | 205 | 242 | CON 234 + ACK 8 = **242** (UDP) | 294 / 298 / 4 / 1 |
| CoAPS | 205 | 300 | Registo DTLS 317 + ACK cifrado 93 = **410** (UDP) | 20 / 20 / 0 / 0 |

| Protocolo | Deteção da perda | Restabelecimento | Energia por leitura entregue |
|---|---|---|---|
| MQTT | *a preencher* | *a preencher* | *a preencher* |
| WS | *a preencher* | *a preencher* | *a preencher* |
| CoAP | ~62–93 s (fim das retransmissões) | *a preencher* (ver nota) | *a preencher* |
| CoAPS | *a preencher* | *a preencher* | *a preencher* |

## Ficheiros
| Ficheiro | O que mostra |
|---|---|
| [`MQTT-Summary.png`](MQTT-Summary.png) | Resumo MQTT: `delivered=10 sent=10 resent=4 unacked=0`, payload 204 B, protocolo 232 B |
| [`WS-Summary.png`](WS-Summary.png) | Resumo WS: `delivered=10 sent=10 resent=0 unacked=0`, payload 205 B, protocolo 243 B |
| [`CoAP-Summary.png`](CoAP-Summary.png) | Resumo CoAP: `delivered=294 sent=298 resent=4 unacked=1`, payload 205 B, protocolo 242 B, `restore: n=1 last=515966 ms` |
| [`CoAPs-Summary.png`](CoAPs-Summary.png) | Resumo CoAPS: `delivered=20 sent=20 resent=0 unacked=0`, payload 205 B, protocolo 300 B |
| [`MQTT-Bytes.png`](MQTT-Bytes.png) | Wireshark (`mqtt`): PUBLISH QoS 1 de 283 B na trama (229 B de MQTT, Msg Len 226) e PUBACK de 58 B (4 B de MQTT) |
| [`WS-Bytes.png`](WS-Bytes.png) | Wireshark (`websocket`): frame binária mascarada de 283 B (237 B = 8 de WebSocket + 229 de MQTT) e respostas de 60 B |
| [`CoAP-Bytes.png`](CoAP-Bytes.png) | Wireshark (`coap`): CON POST de 276 B na trama (234 B de CoAP: 205 de payload + 29 de cabeçalho, token e opções) e ACK 2.04 de 50 B (8 B de CoAP) |
| [`CoAPs-Bytes.png`](CoAPs-Bytes.png) | Wireshark (`dtls`): *Application Data* de 359 B na trama (317 B de UDP) e de 135 B (93 B de UDP) |

## Análise
* **Bytes:** a estimativa do nó coincide com o Wireshark no MQTT (232 vs 233), no WS (243) e no CoAP (242). O CoAP tem o cabeçalho mais pequeno e não acrescenta os ACKs e cabeçalhos de 20 B do TCP, que o MQTT e o WS somam a cada mensagem.
* **CoAPS:** a estimativa do nó (300 B) assume 29 B de sobrecarga por registo DTLS (cifra AES-CCM-8). O Wireshark mostra ~83–85 B por registo, o que indica que a sessão negociou outra cifra (por exemplo, CBC com HMAC-SHA256, que acrescenta IV, MAC e *padding*); a cifra efetiva vê-se no *Server Hello* da captura. O valor medido (410 B) é o correto; a segurança custa ~70 % de bytes a mais do que o CoAP.
* **Fiabilidade:** nenhuma leitura se perdeu em nenhum protocolo. `resent` e `unacked` correspondem a envios repetidos depois de uma perda de confirmação; o servidor identifica os duplicados pelo `seq` (*at-least-once*).
* **Deteção da perda:** no MQTT e no WS a queda do broker é detetada logo pelo TCP. No CoAP, sem ligação, só se deteta quando as retransmissões se esgotam (~62–93 s com ACK_TIMEOUT 2 s e MAX_RETRANSMIT 4); até lá o nó mostra o servidor ligado e acumula as leituras no cartão.
* **Nota sobre o `restore` do CoAP:** os 515 966 ms incluem o tempo em que o servidor esteve desligado durante o teste; não é o tempo de reconexão do protocolo.

## Como foram feitas as medições
1. `sampling_period` = 10 s, nenhum telemóvel ligado por BLE; o URI trocado em execução (RF13).
2. Bytes e fiabilidade: resumo após 10 entregas e uma leitura com a respetiva confirmação no Wireshark.
3. Restabelecimento: parar o servidor/broker (Ctrl+C), esperar a deteção, voltar a ligar e ler `link restored: N ms`.
4. Energia: PPK2 (Ampere meter, 10 kS/s), seleção do bloco de uma leitura entregue; E = carga × 3,3 V, e energia extra = (carga − corrente de repouso × tempo) × 3,3 V.
