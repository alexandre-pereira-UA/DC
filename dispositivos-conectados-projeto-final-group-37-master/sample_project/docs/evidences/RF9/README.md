# Evidências — RF9' (configuração por BLE com emparelhamento seguro)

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
| `PedidoEmparelhamentoPasskey.png` | `BLE connected` e, ao tentar aceder ao serviço, `Pairing requested: passkey shown on TFT` |
| `../RF5-RF12-RF13/PassKey.jpeg` (ou `RF9_passkey_tft.jpeg`, se for movido) | Ecrã com `BLE PAIRING - PASSKEY: 773457 / INTRODUZA NO TELEMOVEL` |
| `LigacaoCifradaAutentBond.png` | `Link security: encrypted=1 authenticated=1 bonded=1 key_size=16`: ligação cifrada, autenticada (MITM) e com *bond*, chave de 128 bits |
| `EscritaAutentAplicada.png` | Escrita na característica 1 numa ligação autenticada: `Period 15 s via BLE: ESP_OK` |
| `ReconexaoBondSemPasskey.png` | Reconexão com o *bond* guardado: escrita aceite (`Period 10 s via BLE: ESP_OK`) sem novo pedido de passkey |
| `EmparelhamentoFailed.png` | `encrypted=0 authenticated=0 bonded=0` e `Pairing/encryption failed: status=13` (`BLE_HS_ETIMEOUT`: passkey não introduzida a tempo) |
| `Conectar.mp4` | Primeiro emparelhamento: passkey no TFT, introduzida no nRF Connect, acesso ao serviço |
| `ReconectarBond.mp4` | Desligar e voltar a ligar: o telemóvel liga-se sem pedir a passkey |
| `PassErrada.mp4` | Passkey errada: o emparelhamento é recusado e as características continuam inacessíveis |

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