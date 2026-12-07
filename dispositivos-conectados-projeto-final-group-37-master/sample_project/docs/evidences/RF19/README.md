# Evidências — RF19 (nível de bateria por BLE e telemetria)

> Esta pasta também evidencia o **RNF5** (modo da bateria alterado em execução, sem recompilar).

O nó reporta o nível de bateria pelo **Battery Service** (`0x180F`, característica Battery Level
`0x2A19`, leitura e notificação), no campo `battery_pct` da telemetria (com `power_source`) e no ecrã
(linha `BATT`) (ADR 0020).

* **USB** (por omissão, como pedido pelo docente): a placa não tem bateria, por isso o nível é sempre **100 %**.
* **Simulado** (demonstração): bateria virtual com `capacity_mah` e `start_pct`, descarregada a cada amostra pela corrente do estado atual do nó (`base_ma` + `wifi_ma` com Wi-Fi + `ble_ma` com cliente BLE), acelerada por `time_scale`. Avisos no `audit.log`: 9001 (≤ 20 %) e 9002 (vazia).

O modo é definido no bloco `power` do `config.json` e pode ser alterado em execução por BLE
(característica `E0C0DE07`: `1:usb`, `1:simulated` ou `1:{json}`) ou pela telemetria.

## Ficheiros
| Ficheiro | O que mostra |
|---|---|
| [`USB-Mode.png`](USB-Mode.png) | Bloco `power` com `"source": "usb"` |
| [`USB-URI.png`](USB-URI.png) | Escrita `1:usb` na característica 7 → `Power config via BLE` → `Power: USB (no battery), level reported as 100 %` |
| [`nRFConnectUSB.png`](nRFConnectUSB.png) | nRF Connect: Battery Level `0x2A19` = **100 %**, notificações ativas |
| [`USBUri.mp4`](USBUri.mp4) | Passagem para o modo USB pelo nRF Connect |
| [`Simulated-Mode.png`](Simulated-Mode.png) | Bloco `power` simulado: 1000 mAh, início a 22 %, ×60, correntes 2 / 20 / 3 mA |
| [`Simulated-URI.png`](Simulated-URI.png) | Escrita `1:simulated` → `Config changed by ble` → `Power: simulated battery 1000 mAh, start 22 %, x60` |
| [`nRFConnectSimulated.png`](nRFConnectSimulated.png) | nRF Connect: Battery Level a **16 %**, a descer com notificações |
| [`SimulatedUri.mp4`](SimulatedUri.mp4) | Passagem para o modo simulado e descida do nível |

## Teste 1 — Alimentação USB
| Campo | Valor |
|---|---|
| Procedimento | 1. No nRF Connect, emparelhar e escrever `1:usb` na `E0C0DE07`.<br>2. Ler o Battery Level e ativar as notificações. |
| Resultado | O nó passa a USB (`audit.log` 9000) e reporta 100 % no BLE, na telemetria (`"battery_pct": 100, "power_source": "usb"`) e no ecrã. |

## Teste 2 — Bateria simulada
| Campo | Valor |
|---|---|
| Procedimento | 1. Escrever `1:simulated` (ou o JSON completo) na `E0C0DE07`.<br>2. Acompanhar o Battery Level com notificações. |
| Resultado | O nível começa no `start_pct` e desce a cada amostra; a ≤ 20 % o ecrã mostra o valor a vermelho e o `audit.log` regista 9001. Com o Wi-Fi desligado, a descida abranda (deixa de contar `wifi_ma`). |

## Observações
* Ao chegar a 0 % o nó continua a funcionar normalmente: a bateria é só simulada (9002, uma vez).
* Mudar a capacidade, `start_pct` ou `time_scale` recomeça a bateria virtual; mudar só as correntes mantém a carga.
* As correntes do modo simulado devem ser as medidas com a PPK2 (ADR 0019).
