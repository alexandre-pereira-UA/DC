# ADR 0021: Medição de custo e fiabilidade por transporte (RF16)

* **Data:** 2026-12-03
* **Estado:** Aceite
* **Requisitos associados:** RF16, RF5', RF12, RF13, RF15

## Contexto
O RF16 pede a comparação dos transportes (MQTT, MQTT sobre WebSocket, CoAP e CoAPS) em bytes por leitura, fiabilidade, tempo de restabelecimento depois de uma falha e energia por entrega. Os números têm de vir do próprio nó e ser comparáveis entre protocolos: o mesmo JSON, a mesma lógica de entrega (ADR 0017) e a mesma definição de "entregue" (ADR 0018).

## Decisão
1. **Estatísticas no `telemetry.c`**, comuns aos quatro transportes, porque são medidas na lógica de entrega e não no transporte:
   * `sent` (envios, incluindo reenvios), `resent` (leituras enviadas mais do que uma vez, pelo `seq`), `delivered` (confirmadas por PUBACK ou ACK) e `unacked` (envios sem confirmação, contados nos callbacks do transporte);
   * bytes de payload (JSON) e bytes de protocolo por leitura, pedido mais confirmação, sem os cabeçalhos IP/TCP/UDP;
   * tempo de restabelecimento: da perda detetada até à primeira entrega confirmada depois dela (último, médio e máximo).
2. **Bytes de protocolo:** calculados a partir do tamanho da mensagem de cada protocolo (cabeçalho fixo, tópico ou opções, payload, confirmação). Para CoAPS soma-se o overhead do registo DTLS (29 B: cabeçalho 13 + nonce explícito 8 + tag 8 com AES-128-CCM-8), a confirmar no Wireshark. Valores esperados para um payload de 200 B: MQTT 228 B, WS 238 B, CoAP 237 B, CoAPS cerca de 295 B.
3. **Relatório:** uma linha `RF16 [<uri>] summary` no log a cada 10 leituras entregues, e uma `final` quando o transporte é parado. As estatísticas são reiniciadas a cada troca de transporte (RF13), para cada linha corresponder a um só protocolo.
4. **Marcador para a PPK2:** o GPIO 4 (`PIN_PPK_MARKER`) fica alto desde o primeiro envio até não haver nada em voo. Ligado à entrada digital D0 da PPK2, delimita no perfil de corrente o intervalo de cada entrega. A carga nesse intervalo, multiplicada por 3,3 V, dá a energia por entrega.

## Alternativas consideradas
* **Medir os bytes só no Wireshark.** Continua a ser a validação, mas obrigava a uma captura por cada teste. O nó a contar permite comparar em qualquer altura e confirmar com uma só captura por protocolo.
* **Contar estatísticas dentro de cada transporte.** Repetiria a mesma lógica quatro vezes e as definições podiam divergir.
* **Marcar o início e o fim só pelo log.** O tempo da porta série não está alinhado com o da PPK2; o pino está.
* **CBOR em vez de JSON.** Reduziria o payload, mas mudaria o que se está a comparar (ADR 0018). Fica como trabalho futuro.

## Consequências
* O GPIO 4 fica reservado para o marcador (`board_pins.h`).
* Os bytes de protocolo são um cálculo, não uma captura: a diferença para o Wireshark (por exemplo, opções CoAP extra ou registos DTLS de handshake) tem de ser explicada nas evidências.
* A energia por entrega inclui o tempo à espera da confirmação, com o rádio ligado. É o custo real de uma entrega confirmada, não só o da transmissão.
* Resultados (tabela por protocolo com bytes, entregas, perdas, restabelecimento e energia): a preencher com as medições, em `docs/evidences/RF16/`.