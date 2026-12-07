# Evidências — RF9' (configuração por BLE com emparelhamento seguro)

> Esta pasta também evidencia o **RNF6** (a password do Wi-Fi é só de escrita e as características de configuração exigem ligação cifrada e autenticada), o **RNF5** (período alterado por BLE sem recompilar) e o **RNF4** (passkey mostrada no ecrã).

O serviço GATT proprietário de configuração (UUID base do grupo `E0C0DE00-0000-4000-8000-00000000040C`)
só aceita leituras e escritas numa ligação **cifrada e autenticada**. O emparelhamento usa apenas
**LE Secure Connections** com proteção **MITM por passkey**, mostrada no ecrã TFT, e os *bonds* ficam
guardados em NVS (ADR 0015).

## Implementação (resumo)
| Aspeto | Como está feito |
|---|---|
| Método de emparelhamento | `sm_sc = 1`, `sm_mitm = 1`, `sm_io_cap = BLE_HS_IO_DISPLAY_ONLY` (`ble_gap.c`); `CONFIG_BT_NIMBLE_SM_SC_ONLY=1` e `CONFIG_BT_NIMBLE_SM_LEGACY=n` (sem *legacy pairing*) |
| Passkey | 6 dígitos aleatórios (`esp_random`), mostrados no TFT só durante o emparelhamento; nunca aparecem no log |
| Bonds | `sm_bonding = 1` e `CONFIG_BT_NIMBLE_NVS_PERSIST=y`: sobrevivem a reinícios |
| Proteção das características | Período, SSID, URI: `READ/WRITE` + `_ENC` + `_AUTHEN`; password e comando: só escrita, `_ENC` + `_AUTHEN`; estado: leitura cifrada e notificação |
| Password do Wi-Fi | Só escrita: não pode ser lida por BLE; no eco aparece apenas `wifi_pass_set` |
| Falhas | PIN errado ou sem resposta: o emparelhamento falha, a ligação fica sem cifra e as características protegidas não são acessíveis (código 6003 no `audit.log`) |

## Ficheiros
| Ficheiro | O que mostra |
|---|---|
| [`Pairing-Request.png`](Pairing-Request.png) | `BLE connected` e, ao tentar aceder ao serviço, `Pairing requested: passkey shown on TFT` |
| [`PassKey.jpeg`](PassKey.jpeg) | Ecrã com `BLE PAIRING - PASSKEY: 773457 / INTRODUZA NO TELEMOVEL` |
| [`Bond-Auth-Encrip-Connection.png`](Bond-Auth-Encrip-Connection.png) | `Link security: encrypted=1 authenticated=1 bonded=1 key_size=16`: ligação cifrada, autenticada (MITM) e com *bond*, chave de 128 bits |
| [`Authenticated-Wtrite-Aplicatted.png`](Authenticated-Wtrite-Aplicatted.png) | Escrita na característica 1 numa ligação autenticada: `Period 15 s via BLE: ESP_OK` |
| [`Bond-Reconection-noPasskey.png`](Bond-Reconection-noPasskey.png) | Reconexão com o *bond* guardado: escrita aceite (`Period 10 s via BLE: ESP_OK`) sem novo pedido de passkey |
| [`PairingFailed.png`](PairingFailed.png) | `encrypted=0 authenticated=0 bonded=0` e `Pairing/encryption failed: status=13` (`BLE_HS_ETIMEOUT`: passkey não introduzida a tempo) |
| [`Connected.mp4`](Connected.mp4) | Primeiro emparelhamento: passkey no TFT, introduzida no nRF Connect, acesso ao serviço |
| [`Reconnect-Bond.mp4`](Reconnect-Bond.mp4) | Desligar e voltar a ligar: o telemóvel liga-se sem pedir a passkey |
| [`WrongPasskey.mp4`](WrongPasskey.mp4) | Passkey errada: o emparelhamento é recusado e as características continuam inacessíveis |
| [`Cancel-PassKey.mp4`](Cancel-PassKey.mp4) | Pedido de passkey cancelado no telemóvel: o emparelhamento falha e o serviço continua inacessível |
| [`Pairing-Failed-Log.png`](Pairing-Failed-Log.png) | Monitor: `Pairing requested: passkey shown on TFT` → `encrypted=0 authenticated=0 bonded=0` → `Pairing/encryption failed: status=1288` (passkey errada) |
| [`Log-Auth-Failed.jpeg`](Log-Auth-Failed.jpeg) | Registo da falha de autenticação |
| [`AuditLog-Pairing-Failed.png`](AuditLog-Pairing-Failed.png) | `audit.log`: `2,112512,0,WARN,6003,"BLE pairing failed"` |

## Teste 1 — Emparelhamento com passkey no ecrã
| Campo | Valor |
|---|---|
| Procedimento | 1. Apagar *bonds* antigos no telemóvel.<br>2. No nRF Connect, ligar ao `EcoNode-1036` e ler uma característica do serviço de configuração.<br>3. Introduzir a passkey mostrada no TFT. |
| Resultado | O acesso a uma característica protegida inicia o emparelhamento; a passkey aparece no TFT; após a introdução, a ligação fica `encrypted=1 authenticated=1 bonded=1 key_size=16` e a escrita do período é aplicada (`ESP_OK`). |

## Teste 2 — Persistência do *bond*
| Campo | Valor |
|---|---|
| Procedimento | Desligar o telemóvel (e reiniciar a placa) e voltar a ligar. |
| Resultado | O telemóvel volta a ligar-se cifrado sem nova passkey e as escritas continuam a ser aceites. |

## Teste 3 — Passkey errada e passkey não introduzida
| Campo | Valor |
|---|---|
| Procedimento | 1. Introduzir uma passkey errada.<br>2. Repetir sem introduzir nenhuma passkey. |
| Resultado | Em ambos os casos o emparelhamento falha (`Pairing/encryption failed`), a ligação fica `encrypted=0 authenticated=0` e o serviço de configuração não pode ser lido nem escrito. Sem resposta, o emparelhamento termina pelo timeout de 30 s do SMP (`status=13`). |

## Registos no `audit.log`
Formato: `format_version,uptime_ms,utc_ms,nível,código,"mensagem"`.

| Código | Mensagem | Quando |
|---|---|---|
| 6002 | `BLE link encrypted` | Emparelhamento ou reconexão com *bond* bem-sucedidos |
| 6003 | `BLE pairing failed` | Passkey errada ou não introduzida |