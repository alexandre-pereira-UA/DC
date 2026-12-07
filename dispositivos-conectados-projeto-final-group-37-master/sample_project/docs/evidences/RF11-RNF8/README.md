# Evidências — RF11 (gestão de energia) e RNF8 (orçamento energético)

**Meta do grupo:** D = 6 → **L = 25 %**. A corrente média da v2.0 tem de ser ≤ 25 % da v1.0, no mesmo
cenário, com amostragem ≥ 60 s, BLE detetável e telemetria operacional.

## Resultado

| Versão | Corrente média (180 s) | Em relação à v1.0 |
|---|---|---|
| v1.0 | **79,49 mA** | 100 % |
| v2.0 | **18,81 mA** | **23,7 %** (redução de 76,3 %) |
| Meta (L = 25 %) | ≤ 19,87 mA | ≤ 25 % |

**RNF8 cumprido:** 18,81 / 79,49 = 23,7 % ≤ 25 %.

## Cenário de medição (igual nas duas versões)
* PPK2 em modo **Ampere meter**, ligado ao jumper **J5** (corrente do módulo e do ecrã), 10 kS/s, 180 s.
* `sampling_period` = **60 s**; telemetria por `ws://test.mosquitto.org:8080`; mesmo hotspot (2,4 GHz).
* BLE a anunciar (**detetável**) e **nenhum telemóvel ligado**.
* Potenciómetro **no máximo** (fim do curso, a única posição reprodutível).
* v2.0: medição iniciada com o servidor ligado, sem pendentes e com o ecrã já escurecido.

## O que reduziu o consumo (RF11, ADR 0019)
* **Light sleep automático** com DFS 40–160 MHz e *tickless idle*: o chip passa ~72 % do tempo a dormir (`PM-Profiling.png`).
* **Ecrã:** escurece para 1 % 5 s depois da última atividade (com período ≥ 45 s) e volta ao brilho do potenciómetro com uma leitura nova, BOOT, BLE, Wi-Fi ou servidor (`Backlight-Dim.png`).
* **Wi-Fi:** `WIFI_PS_MAX_MODEM`, `listen_interval` 20, potência máxima de transmissão 10 dBm.
* **BLE:** anúncio a ~3 s; *modem sleep* do controlador.
* **LED de estado:** brilho a 25 % (poupa ~1 mA, medido).
* **Tarefas:** sem *polling*; as tarefas esperam por eventos, filas ou notificações.

## Ficheiros
| Ficheiro | O que mostra |
|---|---|
| [`v1-180s.png`](v1-180s.png) / [`v1-180s.ppk2`](v1-180s.ppk2) | v1.0: média de **79,49 mA** em 3:00,4 min; patamar ~70 mA e picos até ~370 mA |
| [`v2-180s.png`](v2-180s.png) / [`v2-180s.ppk2`](v2-180s.ppk2) | v2.0: média de **18,81 mA** em 3:00 min; patamar baixo, picos do Wi-Fi/BLE e um bloco por leitura (a cada 60 s) |
| [`PM-Config.png`](PM-Config.png) | Arranque: `Frequency switching config: CPU_MAX 160, APB_MIN 40, Light sleep: ENABLED` e `Power management: DFS 40-160 MHz, automatic light sleep ON` |
| [`PM-Profiling.png`](PM-Profiling.png) | `esp_pm_dump_locks` (`CONFIG_PM_PROFILING`): **72 % do tempo em SLEEP**, 6 947 entradas em light sleep; o Wi-Fi segura o APB_MAX 23 % do tempo |
| [`Backlight-Dim.png`](Backlight-Dim.png) | Leitura nova → `Screen brightness restored` → 5 s depois `No interaction: screen dimmed to minimum` |
| [`v1-180s-PhoneHotspot.png`](v1-180s-PhoneHotspot.png) | Medição anterior da v1.0 (hotspot do telemóvel): 79,67 mA. Não usada no cálculo |
| [`v2-180s-BLEConnected.png`](v2-180s-BLEConnected.png) | v2.0 **com um telemóvel ligado por BLE**: 25,55 mA. Fora do cenário do RNF8 (com ligação ativa o nó deixa de anunciar); mostra o custo de uma ligação BLE (~6–7 mA) |

## Observações
* **Telemóvel ligado:** com uma ligação BLE ativa há eventos de ligação a cada ~30–50 ms e a média sobe para ~25,5 mA. O RNF8 pede o BLE **detetável**, não ligado; e no nó, com um cliente ligado, o anúncio para.
* **Janelas de Wi-Fi:** o RNF8 permite telemetria só em janelas documentadas. Não foram usadas: o nó fica sempre contactável (configuração remota, CoAP Observe), e a meta foi cumprida sem elas (ADR 0019).
* Os ficheiros `.ppk2` abrem no Power Profiler (nRF Connect for Desktop) para rever as medições.
