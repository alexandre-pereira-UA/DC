# Evidências — RF17 (nenhuma leitura se perde) e RF18 (leituras por confirmar)

Cada leitura é gravada no microSD antes de ser enviada e só sai da fila quando o servidor confirma a
entrega (PUBACK no MQTT/WS, ACK 2.04 no CoAP). Sem rede, as leituras acumulam-se na fila; quando a
ligação volta, são enviadas por ordem a partir do cursor, em janela de 4 com confirmação cumulativa
(ADR 0012, ADR 0017). O número de leituras por confirmar está sempre visível no ecrã (linha PEND) e
vai em cada mensagem de telemetria (campo `pending`).

## Ficheiros
| Ficheiro | Requisito | O que mostra |
|---|---|---|
| `PendingTFT.jpeg` | RF18 | Ecrã com a linha PEND: número de leituras ainda não confirmadas |
| `Pending-Telemetry.png` | RF18 | Campo `pending` nas mensagens de telemetria |
| `No-Loss-Seq-WS.png` | RF17, RF18 | Monitor depois de ~108 s sem rede: `seq` 16394 → 16409 enviados por ordem e sem falhas, pendentes a descer até 0; depois, a leitura seguinte é gravada (`Stored seq 16409 (1 pending)`) e confirmada (`0 pending`). Resumo RF16: `delivered=34 sent=34 resent=0 lost=0`, restabelecimento em 107 965 ms |
| `Broker-Puback-Backlog.png` | RF17 | Broker Mosquitto: cada `PUBLISH` QoS 1 do atraso recebe `PUBACK`; os identificadores (`m38691`, `m30698`, …) são os mesmos que o monitor associa a cada `seq` (`Sent seq 16394 (id 38691)`, …) |

## Teste — Perda de rede sem reinício
| Campo | Valor |
|---|---|
| Procedimento | 1. Com o nó a enviar por `ws://<IP do portátil>:9001` (`SRV` no ecrã), abrir o monitor sem reiniciar a placa (`idf.py monitor --no-reset`).<br>2. Desligar o hotspot durante ~2 min e observar o PEND.<br>3. Voltar a ligar o hotspot e observar o monitor e o broker. |
| Resultado | Sem rede, as leituras ficaram guardadas no SD e o PEND subiu. Ao voltar a rede, as leituras pendentes foram entregues por ordem (`seq` consecutivos, sem `jump`), cada uma confirmada por PUBACK, até 0 pendentes. Nenhuma leitura foi perdida nem repetida (`resent=0`). |

## Observações
* **Saltos de `seq` noutras evidências** (`jump from …`) correspondem a reinícios da placa (RESET, flash
  ou abertura do monitor, que reinicia o chip): o `seq` é guardado em NVS por blocos de 64 e, depois de
  um reinício, retoma no bloco seguinte para nunca repetir um número. Não são leituras perdidas.
* **`unacked` no resumo RF16** conta envios que ficaram sem confirmação e foram reenviados, não leituras
  perdidas; a garantia é *at-least-once* e o servidor assinala os duplicados pelo `seq`.