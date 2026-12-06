# ADR 0014: Formato v2 do registo de auditoria (RF4)

* **Data:** 2026-11-23
* **Estado:** Aceite
* **Requisitos associados:** RF4, RF4', RNF6

## Contexto
O `audit.log` da v1.0 tinha apenas o *uptime* e reutilizava códigos de evento entre módulos (por exemplo, 2000 significava "DHT20 recuperado" no sensor e "Wi-Fi ligado" no `wifi_manager`), o que lhe retirava valor de auditoria. Numa evidência, linhas de leituras apareceram misturadas no `audit.log`.

## Decisão
1. **Formato v2:** `format_version,uptime_ms,utc_ms,level,code,message`. O `utc_ms` é preenchido quando o relógio já foi sincronizado (bit `TIME_SYNCED`) e vale 0 caso contrário.
2. **Códigos únicos por módulo**, definidos num único enum em `oplog.h`: 1xxx sistema, 2xxx sensor, 3xxx armazenamento, 4xxx telemetria, 5xxx Wi-Fi, 6xxx BLE, 8xxx tempo.
3. **Rotação:** se o `audit.log` existente tiver o cabeçalho v1, é renomeado para `audit_v1.log` e criado um ficheiro novo, em vez de misturar formatos.
4. As leituras e o log ficam em ficheiros separados (segmentos da fila e `audit.log`).
5. Nenhum código regista credenciais: só se registam tamanhos ou estados.

## Alternativas consideradas
* **Gamas de códigos definidas em cada módulo:** sem um lugar único, as colisões voltam a ser possíveis.
* **Acrescentar a coluna UTC sem rodar o ficheiro:** linhas v2 ficariam debaixo de um cabeçalho v1.

## Consequências
* O `oplog` passa a depender do `system_status` (bit `TIME_SYNCED`); o `timesync` regista no `oplog` sem dependência circular.
* Um módulo novo recebe uma gama de códigos nova no enum.

## Atualização 2026-12-06: gamas de códigos
* Gamas acrescentadas: **7xxx configuração** (7000–7010) e **9xxx fonte de energia** (9000–9003, ADR 0019 e 0020).
* 7010: `config.json` lido depois de o cartão ser inserido (ADR 0011).