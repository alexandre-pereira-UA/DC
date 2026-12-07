# Evidências — RNF7 (interfaces públicas e independência dos módulos)

Cada módulo é um componente ESP-IDF em `components/` com uma interface pública em `include/`. Os
cabeçalhos fora de `include/` são privados: só o próprio componente os vê. Cada `CMakeLists.txt`
declara as dependências (`REQUIRES` / `PRIV_REQUIRES`), e um componente só usa outro através do
cabeçalho público desse outro.

| Componente | Interface pública | Cabeçalhos privados |
|---|---|---|
| `ble` | `ble.h` | `ble_config.h`, `ble_gap.h`, `ble_ess.h`, `ble_battery.h` |
| `storage` | `storage.h` | `storage_queue.h` (formato da fila) |
| `telemetry` | `telemetry.h` | `transport.h` (interface entre a telemetria e os transportes MQTT/CoAP) |
| `sensor` | `sensor_dht20.h` | `seq_counter.h` |
| restantes (`config`, `display`, `oplog`, `backlight`, `status_led`, …) | um `.h` em `include/` | — |

**Consumidores independentes:** o ecrã, o LED, o BLE e o `backlight` leem o estado pelo `system_status`
(ADR 0006) e as leituras pelo `sample_hub` (ADR 0001); nenhum deles inclui cabeçalhos da rede ou do
cartão. Exemplo: o `display` não inclui `telemetry.h` nem `wifi_manager.h`.

**Exemplo prático:** o RF12 (CoAP) e o RF15 (CoAPS) foram acrescentados só dentro da `telemetry`,
implementando o `transport.h`; nenhum outro componente mudou (ADR 0018).

## Ficheiros
| Ficheiro | Componentes |
|---|---|
| [`Components-1.png`](Components1.png) | `backlight`, `ble`, `board`, `config` |
| [`Components-2.png`](Components2.png) | `config`, `display`, `oplog`, `power_mgmt`, `power_source` |
| [`Components-3.png`](Components3.png) | `sample_data`, `sample_hub`, `sensor`, `status_led` |
| [`Components-4.png`](Components4.png) | `storage`, `system_status`, `telemetry`, `timesync` |
| [`Components-5.png`](Components5.png) | `wifi_manager` |
