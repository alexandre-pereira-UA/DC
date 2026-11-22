# ADR 0013: Número de sequência persistente e hora UTC por SNTP (RF4')

* **Data:** 2026-11-21
* **Estado:** Aceite
* **Requisitos associados:** RF4', RF1, RNF5

## Contexto
O RF4' exige registos com data e hora UTC e um número de sequência monótono que sobreviva a reinícios. O contador da v1.0 recomeçava a 0 em cada arranque e o tempo era apenas o *uptime*. A placa não tem relógio com bateria: a hora só é conhecida depois de uma sincronização.

## Decisão
1. **`seq` em NVS por blocos** (`seq_counter.c`, privado ao componente `sensor`): no arranque lê-se `seq_next` e reserva-se um bloco de 64 números, gravando o fim do bloco antes de o usar. Só há uma escrita na flash a cada 64 amostras. Depois de um reinício a numeração continua no fim do último bloco reservado: é monótona, mas pode saltar até 63 números. Cada arranque regista `Boot: seq resumes at S` no `audit.log`.
2. **UTC por SNTP** (componente `timesync`, sem tarefa): o SNTP arranca no primeiro `IP_EVENT_STA_GOT_IP`, com o servidor lido do config (`ntp_server`, por omissão `pool.ntp.org`). Em cada sincronização liga-se o bit `TIME_SYNCED` e regista-se no `audit.log` o par `uptime=U utc=T`.
3. **Leituras anteriores à sincronização:** cada registo leva sempre o `uptime_ms`; enquanto não há sincronização `utc_ms = 0` e o flag `TIME_VALID` fica a 0. Para um registo desse arranque (`seq` ≥ S) a hora reconstrói-se como `T − (U − uptime_ms)`. **Os registos nunca são reescritos no cartão**, para preservar o seu valor de auditoria.
4. **Formato no cartão:** na estrutura a hora é `utc_ms` (inteiro, sem fuso horário); no CSV é escrita em ISO 8601 UTC com milissegundos (`2026-11-22T17:33:15.250Z`), para que a data e a hora sejam legíveis sem conversão. Antes da sincronização escreve-se `0000-00-00T00:00:00.000Z`, com a mesma largura.

## Alternativas consideradas
* **Gravar o `seq` em cada amostra:** sem lacunas, mas uma escrita na flash por amostra (desgaste e consumo).
* **Obter o `seq` a partir do último registo do SD:** falha quando o cartão está ausente no arranque.
* **Corrigir a hora dos registos antigos no cartão depois do SNTP:** obriga a reescrever dados já gravados.

## Consequências
* O registo no cartão passa de 59 B para 70 B e o `format_version` dos registos passa a 3; segmentos no formato anterior não são compatíveis.
* O `sensor` passa a depender de `nvs_flash` e `timesync`; o `timesync` depende do event loop criado em `app_main` antes do Wi-Fi.
* Saltos no `seq` entre arranques não são perdas: explicam-se pela linha `Boot: seq resumes at` do `audit.log`.