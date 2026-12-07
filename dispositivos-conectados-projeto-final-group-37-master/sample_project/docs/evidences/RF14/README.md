# Evidências — RF14 (CoAP: CON/ACK, token, retransmissão, duplicados e recurso observável)

> Esta pasta também evidencia o **RF7'** (configuração pela telemetria, validação e eco), o **RNF5** (parâmetros alterados sem recompilar) e o **RNF6** (o eco não mostra segredos).

Com o URI em `coap://` ou `coaps://`, o nó corre também um **servidor CoAP** com dois recursos (ADR 0018):

| Recurso | Métodos | Função |
|---|---|---|
| `/econode/1036/data` | GET, **Observe** | Última leitura; cada leitura nova é notificada aos observadores com mensagens **CON** |
| `/econode/1036/config` | GET, PUT | GET devolve o eco da configuração (sem segredos); PUT aplica uma alteração pelo mesmo caminho da configuração remota (RF7') |

O envio das leituras usa POST **CON** para o servidor; só o **ACK 2.04** conta como entrega. Cada
mensagem leva um **token** próprio, que liga a resposta ao pedido. Sem ACK, a libcoap retransmite
(ACK_TIMEOUT 2 s, MAX_RETRANSMIT 4); o servidor assinala os **duplicados** pelo `seq`.

Ferramentas: `tools/coap_server.py` (servidor) e `tools/coap_client.py` (cliente de teste).

## Ficheiros
| Ficheiro | O que mostra |
|---|---|
| [`Notifications.png`](Notifications.png) | `coap_client.py observe` em `/econode/1036/data`: `subscribed (2.05)` e notificações CON com o número de Observe a subir e o `pending` a descer |
| [`PUT-GET-Config-Applied.png`](PUT-GET-Config-Applied.png) | PUT `{"sampling_period":10}` → `2.04`; GET `/config` → eco com `sampling_period: 10` e `last_change` `telemetry`/`applied`, sem segredos (`wifi_pass_set`, `coap_psk_set`) |
| [`PUT-GET-Config-Rejected.png`](PUT-GET-Config-Rejected.png) | PUT `{"sampling_period":0}` → GET mostra `rejected`, `sampling_period: out of range`; o período continua a 10 |
| [`Monitor-Config-Rejected.png`](Monitor-Config-Rejected.png) | Monitor: `Config received over telemetry` → `Remote config rejected: sampling_period: out of range` → `Config echo sent`; a amostragem continua |
| [`Server-Echo-Tokens.png`](Server-Echo-Tokens.png) | Servidor: eco da recusa e leituras com `mid` e `token` diferentes em cada CON |
| [`AuditLog-Config.png`](AuditLog-Config.png) | `audit.log`: 4000 (servidor ligado), 7008 (rede confirmada), 7005 (aplicada) e 7006 (recusada) |

**Retransmissão e duplicados:** ver [`../RF5-RF12-RF13-RF15/CoAP/Con-Sem-ACK-Resend.png`](../RF5-RF12-RF13-RF15/CoAP/Con-Sem-ACK-Resend.png) (`give up after 4 attempts` e reenvio a partir do cursor) e [`../RF5-RF12-RF13-RF15/CoAP/Server-CoAP.png`](../RF5-RF12-RF13-RF15/CoAP/Server-CoAP.png) (`resent after a lost ACK…`).

## Teste 1 — Recurso observável
| Campo | Valor |
|---|---|
| Procedimento | `python tools/coap_client.py observe coap://<IP da placa>/econode/1036/data` |
| Resultado | O cliente fica registado (`2.05`) e recebe uma notificação CON a cada leitura nova, que confirma com ACK; o número de Observe aumenta a cada notificação. |

## Teste 2 — Configuração por PUT/GET
| Campo | Valor |
|---|---|
| Procedimento | 1. `put …/econode/1036/config '{"sampling_period":10}'` e depois `get …/config`.<br>2. Repetir com `{"sampling_period":0}`. |
| Resultado | O valor válido é aplicado (`2.04`) e passa a ser o período real de amostragem, gravado no cartão; o eco mostra `applied`. O valor fora do intervalo é recusado por inteiro, o período não muda e o eco mostra `rejected` com o motivo. |

## Teste 3 — Confirmações e tokens
| Campo | Valor |
|---|---|
| Procedimento | Observar o servidor durante o envio das leituras. |
| Resultado | Cada POST é CON, com `mid` e `token` próprios, e recebe ACK 2.04; a telemetria só avança o cursor com o ACK. |
