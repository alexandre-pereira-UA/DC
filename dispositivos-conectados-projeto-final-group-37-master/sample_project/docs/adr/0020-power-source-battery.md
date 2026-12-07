# ADR 0020: Fonte de energia e nível de bateria (RF19)

* **Data:** 2026-12-03
* **Estado:** Aceite
* **Requisitos associados:** RF19, RF8, RF5', RNF5, RNF7

## Contexto
O RF19 pede que o nó indique o nível de bateria por BLE e na telemetria. As placas são alimentadas por USB e não têm bateria, por isso não há nada para medir. O docente indicou que, alimentado por USB, o nó deve reportar 100 %, e que simular outros valores para demonstrar a funcionalidade é aceite e valorizado.

## Decisão
1. **Componente `power_source`** (sem tarefa), com dois modos escolhidos no `config.json` (bloco `power`):
   * `"source": "usb"` (valor por omissão): o nível é sempre 100 %;
   * `"source": "simulated"`: bateria virtual com `capacity_mah`, `start_pct` e `time_scale` (fator de aceleração do tempo, para a descarga se ver numa demonstração).
2. **Descarga simulada a partir do estado do nó:** a corrente em cada instante é `base_ma`, mais `wifi_ma` se `SYS_STATUS_WIFI_UP`, mais `ble_ma` se `SYS_STATUS_BLE_CONN`. A carga gasta é integrada de forma preguiçosa: em cada leitura do nível (uma por amostra), aplica-se a corrente atual ao tempo decorrido desde a leitura anterior. As correntes devem ser as medidas com a PPK2 (ADR 0019), para a simulação ter base real.
3. **Configuração em execução:** o componente ouve `CONFIG_EVENT_CHANGED`. Mudar o modo, a capacidade, o nível inicial ou a escala reinicia a bateria virtual; mudar só as correntes mantém a carga restante. Também pelo BLE, na característica E0C0DE07 do serviço de configuração, que entra no mesmo config_submit_json()
4. **BLE:** Battery Service `0x180F` com Battery Level `0x2A19` (`uint8`, 0–100, leitura e notificação), registado em `ble_battery_init()` junto do ESS. A `ble_task` chama `ble_battery_update()` em cada amostra, e só notifica quando o nível muda. O serviço não exige emparelhamento, tal como o ESS.
5. **Telemetria:** o JSON de cada leitura leva `battery_pct` e `power_source` (`usb` ou `simulated`).
6. **`audit.log`:** 9000 modo de alimentação (no arranque e quando muda), 9001 bateria simulada baixa (≤ 20 %), 9002 bateria simulada vazia. Cada aviso é registado uma vez por descarga.

## Alternativas consideradas
* **Ler a tensão do USB ou do VBAT num ADC.** A placa não tem divisor ligado a um pino de ADC nem bateria; o valor seria sempre o mesmo.
* **Descarga linear no tempo.** Mais simples, mas não mostra a diferença entre estados (Wi-Fi ligado, BLE ligado), que é o que liga o RF19 ao RF11.
* **Tarefa própria a atualizar o nível periodicamente.** Acordaria o CPU sem necessidade (RNF1). O nível só é preciso quando há uma amostra para enviar.

## Consequências
* Sem o bloco `power` no `config.json`, o comportamento é o pedido pelo docente (USB, 100 %).
* A bateria simulada não sobrevive a um reinício: volta a `start_pct`. É uma demonstração, não um modelo de bateria real.
* O `config` passou a ter o bloco `power`, validado como os outros (todo-ou-nada pela telemetria, ADR 0011), e o eco inclui-o.
* O `telemetry` e o `ble` passam a depender de `power_source`.
