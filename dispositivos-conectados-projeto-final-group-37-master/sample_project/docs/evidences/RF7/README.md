# Evidências — RF7' (configuração em execução)

> Esta pasta também evidencia o **RNF5** (parâmetros alterados sem recompilar) e o **RNF6** (o eco não mostra segredos: só `wifi_pass_set` e `coap_psk_set`).

A configuração pode ser alterada com o nó a correr por duas origens: o **serviço BLE de configuração**
(RF9') e o **canal de telemetria** (MQTT/WS `econode/1036/config/set`, ou CoAP/CoAPS
`PUT /econode/1036/config`). Todas as alterações passam pela `config_task` (ADR 0011):

1. **Validação antes de aplicar:** uma chave desconhecida ou um valor fora do intervalo recusa a alteração inteira (7006); a configuração em uso não muda.
2. **Persistência atómica:** escreve `config.tmp`, faz `fflush` + `fsync`, apaga o `config.json` e muda o nome do temporário para `config.json`; a versão anterior fica em `config.bak`. No arranque, se faltar o `config.json` e existir o `config.tmp` (corte entre a remoção e o `rename`), o temporário é recuperado.
3. **Reversão automática:** uma alteração de rede (SSID, password, URI) fica 60 s em teste (7007); se o servidor não responder nesse prazo, é reposta a configuração anterior (7009).
4. **Eco:** depois de cada alteração, o nó publica pela telemetria a configuração atual com `last_change` (origem, resultado e motivo), sem password nem PSK.

## Ficheiros

### Validação e eco pela telemetria
| Ficheiro | O que mostra |
|---|---|
| [`MQTT-Set-Applied.png`](MQTT-Set-Applied.png) | MQTTX: publicação `{"sampling_period": 30}` em `config/set` (QoS 1) e eco em `config/state` com `"sampling_period":30` e `"last_change":{"source":"telemetry","result":"applied"}`; segredos só como `wifi_pass_set`/`coap_psk_set` |
| [`MQTT-Set-Rejected.png`](MQTT-Set-Rejected.png) | MQTTX: publicação `{"sampling_period": 0}` e eco com `"result":"rejected","reason":"sampling_period: out of range"`; o período continua a 30 |
| [`Monitor-MQTT-Rejected.png`](Monitor-MQTT-Rejected.png) | Monitor: `Config received over telemetry (23 B)` → `Remote config rejected: sampling_period: out of range` → `Config echo sent`; a amostragem e os envios continuam |
| [`Monitor-MQTT-Applied.png`](Monitor-MQTT-Applied.png) | Monitor: `Config changed by telemetry` → `Sampling period changed to 60 s` → `Config echo sent` |
| [`CoAPs-GET-Rejected.png`](CoAPs-GET-Rejected.png) | Com o nó em `coaps://`: GET a `/econode/1036/config` → `2.05` com `last_change` `rejected` / `sampling_period: out of range` |
| [`Monitor-CoAPs-Rejected.png`](Monitor-CoAPs-Rejected.png) | Monitor: o mesmo valor inválido, recebido por CoAPS, é recusado e o eco é enviado |

### Persistência atómica
| Ficheiro | O que mostra |
|---|---|
| [`Files-Tmp.png`](Files-Tmp.png) | Cartão preparado como depois de um corte entre a remoção do `config.json` e o `rename`: só existe o `config.tmp` |
| [`Recovered-JSON.png`](Recovered-JSON.png) | Arranque: `config.json missing: recovered from config.tmp (interrupted write)` e `Configuration enforced: node=1036, period=60 s`: a configuração foi recuperada, não substituída pelos valores por omissão |
| [`Files-After.png`](Files-After.png) | Cartão depois do arranque: o `config.json` voltou e o `config.tmp` desapareceu |

### Reversão aos 60 s
| Ficheiro | O que mostra |
|---|---|
| [`MQTT-COAP-PreRollback.png`](MQTT-COAP-PreRollback.png) | URI alterado por BLE (`Apply network config: ESP_OK`) às 1 759 394 ms: o MQTT para e o CoAP arranca para um servidor que não responde; começa o período de teste |
| [`Rollback-60s.png`](Rollback-60s.png) | Às 1 819 424 ms (**60,03 s** depois): `Config changed by rollback`, `Telemetry URI changed: CoAP -> MQTT` e resumo `final` do CoAP; o MQTT continua com os pendentes |

## Evidências noutras pastas
| Ponto do RF7' | Ficheiro |
|---|---|
| Validação e eco por CoAP | [`../RF14/PUT-GET-Config-Applied.png`](../RF14/PUT-GET-Config-Applied.png), [`../RF14/PUT-GET-Config-Rejected.png`](../RF14/PUT-GET-Config-Rejected.png), [`../RF14/AuditLog-Config.png`](../RF14/AuditLog-Config.png) (7005, 7006) |
| Alteração por BLE | [`../RF9/Authenticated-Wtrite-Aplicatted.png`](../RF9/Authenticated-Wtrite-Aplicatted.png), [`../RF19/Simulated-URI.png`](../RF19/Simulated-URI.png) |
| Eco depois de uma reversão (`rolled_back`) | [`../RF5-RF12-RF13-RF15/CoAPs/Server-CoAP-CoAPs.png`](../RF5-RF12-RF13-RF15/CoAPs/Server-CoAP-CoAPs.png) |
| Confirmação dentro dos 60 s | [`../RF5-RF12-RF13-RF15/MQTT/CoAPs-MQTT-URI.png`](../RF5-RF12-RF13-RF15/MQTT/CoAPs-MQTT-URI.png) (`New network config confirmed`) |

## Teste 1 — Validação e eco pela telemetria
| Campo | Valor |
|---|---|
| Procedimento | 1. Com o nó em MQTT, subscrever `econode/1036/config/state` no MQTTX.<br>2. Publicar `{"sampling_period": 30}` em `econode/1036/config/set` (QoS 1).<br>3. Publicar `{"sampling_period": 0}`.<br>4. Repetir o valor inválido com o nó em `coaps://` (`coap_client.py put … --key`) e ler o eco (`get`).<br>5. Repor `{"sampling_period": 60}`. |
| Resultado | O valor válido é aplicado, gravado no cartão e usado de imediato; o eco mostra `applied`. O valor 0 é recusado por inteiro, o período não muda e o eco mostra `rejected` com o motivo, tanto por MQTT como por CoAPS. Os ecos nunca contêm a password nem a PSK. |

## Teste 2 — Persistência atómica (simulação de um corte)
| Campo | Valor |
|---|---|
| Procedimento | 1. Com o nó desligado, no PC (PowerShell): `Copy-Item E:\config.json E:\config.tmp` e `Remove-Item E:\config.json`, deixando o cartão como após um corte entre a remoção e o `rename`.<br>2. Pôr o cartão e ligar o nó com o monitor aberto.<br>3. Verificar o cartão no PC. |
| Resultado | No arranque, o nó recupera o `config.json` a partir do `config.tmp` e aplica a configuração completa (credenciais incluídas). No cartão volta a existir só o `config.json`. |

Porque o temporário é necessário: no FAT, o `rename` não substitui um ficheiro existente, por isso
há um instante sem `config.json`. A recuperação no arranque cobre esse instante. Em funcionamento
normal não fica nenhum `config.tmp` no cartão: só existe durante a gravação.

| Momento do corte | Estado do cartão | O que o nó faz |
|---|---|---|
| A escrever o `config.tmp` | `config.json` antigo + `config.tmp` incompleto | Usa o antigo; o temporário é reescrito na gravação seguinte |
| Entre apagar o `config.json` e o `rename` | Só o `config.tmp`, completo | Recupera-o (este teste) |
| Depois do `rename` | `config.json` novo | Usa o novo |

## Teste 3 — Reversão aos 60 s
| Campo | Valor |
|---|---|
| Procedimento | 1. Com o nó em MQTT, mudar o URI por BLE para `coap://<IP>` sem o servidor CoAP a correr.<br>2. Esperar sem ligar o servidor. |
| Resultado | O transporte muda para CoAP e a configuração fica em teste. 60,03 s depois, sem resposta do servidor, a configuração anterior é reposta e a telemetria volta ao MQTT sem perder pendentes. |

## Registos no `audit.log`
| Código | Significado |
|---|---|
| 7005 | Alteração remota aplicada |
| 7006 | Alteração remota recusada (com o motivo) |
| 7007 | Nova configuração de rede em teste (60 s) |
| 7008 | Configuração de rede confirmada |
| 7009 | Configuração de rede revertida |
| 7010 | `config.json` lido depois de o cartão ser inserido |