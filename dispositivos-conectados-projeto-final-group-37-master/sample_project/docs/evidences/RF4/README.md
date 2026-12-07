# Evidências — RF4' (persistência no cartão microSD)

> Esta pasta também evidencia o **RNF2** (sem rede, as leituras continuam a ser gravadas no cartão) e o **RNF6** (o `audit.log` nunca regista credenciais).

Cada leitura é gravada no microSD **antes** de ser enviada: o cartão é a fila persistente de onde a
telemetria lê (RF5', RF17). Uma leitura só sai da fila quando o servidor confirma a entrega; as
confirmações avançam um cursor, não apagam linhas (ADR 0012, ADR 0017).

## Organização no cartão
| Ficheiro | Conteúdo |
|---|---|
| `/sdcard/queue/qNNNNNN.csv` | Segmentos da fila, 1000 registos cada; o segmento atual é o de número maior |
| `/sdcard/queue/cursor.dat` | Posição da última leitura confirmada; duas cópias (A/B) com CRC32, escritas alternadamente, para sobreviver a uma falha a meio da escrita |
| `/sdcard/audit.log` | Registo de operações (formato v2); o log da v1 foi preservado como `audit_v1.log` |
| `/sdcard/config.json` | Configuração (RF7') |

**Formato do registo** (`format_version` 3, 70 bytes de largura fixa, campos com zeros à esquerda):
`format_version,seq,utc,uptime_ms,flags,temp_c,hum_pct`
* `seq`: número de sequência único e crescente, guardado em NVS por blocos de 64 (depois de um reinício salta para o bloco seguinte: nunca se repete);
* `utc`: ISO 8601 com milissegundos (`2026-11-27T18:26:10.767Z`); antes da sincronização SNTP fica `0000-00-00T00:00:00.000Z`;
* `flags`: bit 0 = leitura válida, bit 1 = hora UTC válida (`001` antes do SNTP, `003` depois);
* largura fixa: o cursor pode saltar diretamente para o registo *n* de um segmento (posição = *n* × 70 B).

Os segmentos só são apagados quando falta espaço e todos os seus registos já foram confirmados.

**Formato do `audit.log`:** `format_version,uptime_ms,utc_ms,nível,código,"mensagem"`; `utc_ms` = 0 antes do SNTP.

## Ficheiros
| Ficheiro | O que mostra |
|---|---|
| [`SD-Files.png`](SD-Files.png) | Raiz do cartão: pasta `queue/`, `audit.log` e `config.json` |
| [`Queue-Segments-Cursor.png`](Queue-Segments-Cursor.png) | `queue/` com os segmentos `q000001`–`q000006` e o `cursor.dat`; segmentos completos com 69 KB (1000 × 70 B); os segmentos criados antes do SNTP aparecem com data de 1980 (sem relógio, o FAT usa a data mínima) |
| [`Queue.png`](Queue.png) | Conteúdo de um segmento: cabeçalho, largura fixa com zeros à esquerda, `seq` consecutivos, primeira leitura antes do SNTP (`utc` a zeros, `flags` 001) e as seguintes com hora UTC (`flags` 003), uma por período de amostragem |
| [`AuditLog-Seq-SNTP-Provisioning.png`](AuditLog-Seq-SNTP-Provisioning.png) | `Boot: seq resumes at 16000` → `16064` (salto de bloco após reinício); `utc_ms` = 0 até ao `SNTP sync` (8000); arranque com gestão de energia (9003) e fonte USB (9000); recusa das credenciais → provisionamento → concluído (5003, 5004, 5005, ver RF10) |
| [`AuditLog-SDSensor-Reboot.png`](AuditLog-SDSensor-Reboot.png) | `SD back, dropped: 0 samples` (3003) depois de retirar e recolocar o cartão; `Queue open: N pending` (3004) a crescer entre arranques sem rede (pendentes sobrevivem ao reinício); `DHT20 read failed` → `DHT20 sensor recovered (health check)` (2001 → 2000, ver RF2); `seq` a avançar 64 por arranque (15808 → 15872 → 15936) |

## Teste 1 — Formato e organização da fila
| Campo | Valor |
|---|---|
| Procedimento | 1. Deixar o nó a correr vários períodos de amostragem.<br>2. Desligar, retirar o cartão e abrir `queue/` e um segmento no PC. |
| Resultado | Segmentos de 1000 registos de 70 B, cabeçalho com `format_version`, `seq` consecutivos, hora em ISO 8601 e `flags` coerentes com o estado do relógio. |

## Teste 2 — Persistência entre reinícios
| Campo | Valor |
|---|---|
| Procedimento | Sem rede (hotspot desligado), reiniciar o nó várias vezes. |
| Resultado | No arranque, `Queue open: N pending` mostra os pendentes da sessão anterior; o `seq` retoma no bloco de 64 seguinte, sem repetições. Ao voltar a rede, os pendentes são enviados a partir do cursor (RF17). |

## Teste 3 — Remoção do cartão com o nó a correr
| Campo | Valor |
|---|---|
| Procedimento | Retirar o cartão durante o funcionamento e voltar a colocá-lo. |
| Resultado | A falha é detetada em ≤ 10 s (verificação periódica por CMD13) e assinalada no ecrã e no LED; o cartão é remontado automaticamente (tentativa a cada 3 s) e o `audit.log` regista `SD back, dropped` com o número de leituras perdidas enquanto esteve fora. |

## Observações
* Registos feitos antes do SNTP: ficam com `utc` a zeros e `flags` 001; o `seq` e o `uptime_ms` mantêm a ordem, e o servidor recebe-os assinalados como "sem hora" (ADR 0012).
* Ficheiros com data de 1980: são os criados antes da sincronização SNTP; não afeta o conteúdo.