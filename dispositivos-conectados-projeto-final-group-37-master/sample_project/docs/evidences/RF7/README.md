# Evidências — RF7' (configuração em execução)

> Esta pasta também evidencia o **RNF5** (parâmetros alterados sem recompilar) e o **RNF6** (o eco não mostra segredos).

A configuração pode ser alterada com o nó a correr por duas origens: o **serviço BLE de configuração**
(RF9') e o **canal de telemetria** (MQTT `econode/1036/config/set` ou CoAP `PUT /econode/1036/config`).
Todas as alterações passam pela `config_task` (ADR 0011):

1. **Validação** antes de aplicar: uma chave desconhecida ou um valor fora do intervalo recusa a alteração inteira (7006).
2. **Persistência atómica**: escreve `config.tmp`, faz `fflush` + `fsync` e só depois `rename` para `config.json`; a versão anterior fica em `config.bak`. No arranque, se faltar o `config.json` e existir o `config.tmp` (corte entre a remoção e o `rename`), o temporário é recuperado.
3. **Reversão automática**: uma alteração de rede (SSID, password, URI) fica 60 s em teste (7007); se o servidor não responder nesse prazo, é reposta a configuração anterior (7009).
4. **Eco** do estado: depois de cada alteração, o nó publica a configuração atual com `last_change` (origem, resultado, motivo), sem password nem PSK (`wifi_pass_set`, `coap_psk_set`).

## Ficheiros desta pasta
| Ficheiro | O que mostra |
|---|---|
| [`MQTT-COAP-PreRollback.png`](MQTT-COAP-PreRollback.png) | URI alterado por BLE (`Apply network config: ESP_OK`) às 1 759 394 ms: o MQTT para e o CoAP arranca para um servidor que não responde; começa o período de teste |
| [`Rollback-60s.png`](Rollback-60s.png) | Às 1 819 424 ms (**60,03 s** depois): `Config changed by rollback`, `Telemetry URI changed: CoAP -> MQTT` e resumo `final` do CoAP; o MQTT continua com os 407 pendentes |

## Evidências noutras pastas
| Ponto do RF7' | Ficheiro |
|---|---|
| Validação (recusa) | [`../RF14/PUT-GET-Config-Rejected.png`](../RF14/PUT-GET-Config-Rejected.png), [`../RF14/Monitor-Config-Rejected.png`](../RF14/Monitor-Config-Rejected.png), [`../RF14/AuditLog-Config.png`](../RF14/AuditLog-Config.png) (7006) |
| Alteração pela telemetria e eco | [`../RF14/PUT-GET-Config-Applied.png`](../RF14/PUT-GET-Config-Applied.png), [`../RF14/Server-Echo-Tokens.png`](../RF14/Server-Echo-Tokens.png) |
| Alteração por BLE | [`../RF9/Authenticated-Wtrite-Aplicatted.png`](../RF9/Authenticated-Wtrite-Aplicatted.png), [`../RF19/Simulated-URI.png`](../RF19/Simulated-URI.png) |
| Reversão e eco `rolled_back` | [`../RF5-RF12-RF13-RF15/CoAPs/Server-CoAP-CoAPs.png`](../RF5-RF12-RF13-RF15/CoAPs/Server-CoAP-CoAPs.png) |
| Confirmação dentro dos 60 s | [`../RF5-RF12-RF13-RF15/MQTT/CoAPs-MQTT-URI.png`](../RF5-RF12-RF13-RF15/MQTT/CoAPs-MQTT-URI.png) (`New network config confirmed`) |

## Teste 1 — Reversão aos 60 s
| Campo | Valor |
|---|---|
| Procedimento | 1. Com o nó em MQTT, mudar o URI por BLE para `coap://<IP>` sem o servidor CoAP a correr.<br>2. Esperar sem ligar o servidor. |
| Resultado | O transporte muda para CoAP e a configuração fica em teste. 60,03 s depois, sem resposta do servidor, a configuração anterior é reposta e a telemetria volta ao MQTT sem perder pendentes. |

## Teste 2 — Persistência atómica (simulação de um corte)
| Campo | Valor |
|---|---|
| Procedimento | 1. Com o nó desligado, no PC: copiar `config.json` para `config.tmp` e apagar `config.json` (estado de um corte entre a remoção e o `rename`).<br>2. Ligar o nó.<br>3. Repetir com o `config.json` intacto e um `config.tmp` cortado a meio. |
| Resultado | Caso 1: o nó recupera o `config.json` a partir do `config.tmp` e arranca com a configuração certa. Caso 2: o `config.tmp` incompleto é ignorado e é usado o `config.json`. Em nenhum caso a configuração fica corrompida. |

## Registos no `audit.log`
| Código | Significado |
|---|---|
| 7005 | Alteração remota aplicada |
| 7006 | Alteração remota recusada (com o motivo) |
| 7007 | Nova configuração de rede em teste (60 s) |
| 7008 | Configuração de rede confirmada |
| 7009 | Configuração de rede revertida |
| 7010 | `config.json` lido depois de o cartão ser inserido |
