# Análise de Impacto — EcoNode v1.0 → v2.0

**Grupo 4 · P3 · node_id 1036** · Ponto de partida: tag `v1.0` · Data: 2026-11-22

**Âmbito deste documento:** Os RFs atualizados neste documento foram os — RF1, RF3, RF4, RF6, RF7, RF8 e o RNF1. O **RF2 (TFT)** foi concluído na v1.0 e não sofre alterações na v2.0 (o ADR 0004 mantém-se).

## 1. Alterações à arquitetura (v1.0 → v2.0)

**Amostra e mecanismo de aquisição.** Na v1.0 cada amostra levava apenas o tempo desde o arranque e um `counter` que recomeçava a 0 em cada reinício. Na atualização do RF4, o `sensor_sample_t`(`sample_data.h`, modificação de interface) passou a ter um número de sequência (`seq`) monótono entre reinícios e a hora UTC (`utc_ms`, com o flag `TIME_VALID`). O Message Buffer, mecanismo sorteado, mantém-se, como exige a secção 5; com os campos ordenados do maior para o menor a estrutura continua com 32 B, e a dimensão do buffer foi revista e justificada, protegida por `_Static_assert`.
Módulos: `sensor`(modificação: preenche `seq` e UTC; acréscimo: `seq_counter`, privado) e `sample_hub` (modificação: dimensão do buffer).

**Armazenamento como fila persistente.** Na v1.0 as leituras eram acrescentadas a um `readings.csv` sem qualquer estado de entrega. Na v2.0 o cartão passa a ser a fila de entrega (`storage`: reescrita): segmentos `queue/qNNNNNN.csv` com registos de largura fixa e um cursor de entrega (`cursor.dat`), para que o estado sobreviva a reinícios e a cortes de energia. Os segmentos permitem libertar espaço apagando ficheiros inteiros já confirmados, sem reescrever dados; a largura fixa permite calcular a posição de cada registo e cortar um registo incompleto após uma falha de energia; o CSV mantém os registos legíveis para auditoria. O módulo `storage` passa a expor uma API (`peek_pending`, `ack_up_to`, `pending_count`; modificação de interface) e avisa a tarefa interessada por *task notification* usada apenas como sinal; os dados são lidos pela API, como pede a secção 5. Foi acrescentado o módulo `timesync` (SNTP, sem tarefa própria; acréscimo) e o `audit.log` passou ao formato exigido na versão 2 do projeto, com UTC e códigos de evento únicos por módulo(`oplog`: modificação).

**Configuração.** (`config`: modificação de interface, com o evento novo, e reescrita da gravação). Na v1.0 o `config.json` só era lido no arranque e era gravado sem `fsync`. Agora cada valor é validado antes de ser aplicado, a gravação é atómica (`fsync` seguido de `rename`) e cada alteração é anunciada com o evento `CONFIG_CHANGED` (`esp_event`), que permite, por exemplo, ao sensor aplicar de imediato um novo período.(`sensor`: modificação).

**Tarefas e interfaces.** Os consumidores da v1.0 acordavam periodicamente para verificar se havia trabalho (LED a cada 100 ms, `storage` a cada 100 ms, ecrã a cada 250 ms). Na v2.0 bloqueiam até haver trabalho: a `storage` e o ecrã esperam numa QueueSet e o LED é avisado pelo `system_status` (`sample_hub`, `storage`, `display` e `status_led`: modificação; `system_status`: modificação de interface, com listeners). O controlo de brilho, que estava dentro de `display.c`, passou a componente próprio (`backlight`: acréscimo; `display`: modificação) com ADC calibrado. As declarações `extern` entre ficheiros do BLE foram substituídas por cabeçalhos privados, tal como `storage_queue.h` e `seq_counter.h`(`ble`: modificação de interface, só interna ao componente)..    

## 2. Decisões da v1.0 invalidadas ou revistas

Três ADR da v1.0 são **revistos**, mantendo a decisão de base. O **ADR 0001** mantém o Message Buffer, mas a sua dimensão foi recalculada para a amostra com `seq` e UTC. O **ADR 0003** mantém o *dispatcher* com filas por consumidor, mas os consumidores deixam a espera temporizada e passam a usar QueueSet; o teste do cartão a cada segundo é substituído pela deteção na primeira escrita que falha. O **ADR 0006** mantém o `system_status` como event group, mas acrescenta *listeners* avisados quando um bit muda e um registo dos bits que estiveram ativos, para que o LED não perca um pulso de transmissão curto.

Outras decisões da v1.0, que não tinham ADR próprio, são **invalidadas** e substituídas por ADR novos. O diagrama da v1.0 usava o `config_version` como aviso de alteração, mas no código esse campo é a versão de formato do ficheiro; o aviso passa a ser um evento (**ADR 0011**). O registo de leituras em `readings.csv` sem estado de entrega não cumpre o RF4 atualizado e é substituído pela fila persistente (**ADR 0012**). O tempo apenas como *uptime* e o contador reiniciado no arranque dão lugar ao `seq` em NVS e à hora por SNTP (**ADR 0013**). O formato v1 do `audit.log`, sem UTC e com códigos repetidos entre módulos, é substituído pelo formato v2 (**ADR 0014**). A implementação do RF6 dentro do módulo do ecrã, que contrariava o próprio diagrama, dá lugar ao componente `backlight` (**ADR 0010**).

Mantêm-se sem alteração o **ADR 0002** (mutex do SPI, agora usado também pela fila e pela configuração), o **ADR 0004** (DMA do TFT, RF2), os **ADR 0007** e **0008** (NimBLE e ESS, RF8) e o **ADR 0009** (partições e *build*).

## 3. Estimativa de esforço por requisito

Estimativa em horas-pessoa (cerca de 6 h por dia de trabalho de um elemento do grupo) dos requisitos alterados na v2.0 e dos requisitos ainda não iniciados.

| Requisito | Descrição | Esforço |
| :-- | :-- | :-: |
| RF4 atualizado | UTC, `seq` monótono, cartão como fila persistente | 3 h |
| RF5 atualizado | Leitura entregue só após confirmação (PUBACK) | 3 h |
| RF7 atualizado | Alteração em execução, validação, gravação atómica, reversão aos 60 s, eco | 4 h  |
| RF9 atualizado  | LE Secure Connections, passkey no TFT, associações persistentes | 2 dias |
| RF10 | Provisionamento por BLE: integrar o stash, testar e recolher evidências   | 1 dia |
| RF11 | Estratégia de redução de consumo | 1 dia |
| RF12 | Telemetria por CoAP | 1 dia |
| RF13 | Transporte escolhido pelo URI, troca em execução | 1 dia |
| RF14 | Mensagens CON/ACK e recurso observável | 1 dia |
| RF15 | DTLS com PSK | 4 h |
| RF16 | Comparação MQTT × CoAP com medições | 2 dias |
| RF17 | Nenhuma leitura perdida por falta de rede | 3 h |
| RF18 | Contador de leituras por confirmar | 1 dia |
| RF19 | Nível da fonte de alimentação (Battery Service) | 3 h |

## 4. Conflitos entre requisitos e resolução

1. **RF4 atualizado | mecanismo de aquisição.** A amostra cresce com `seq` e UTC, mas o Message Buffer sorteado tem de se manter. Resolução: campos ordenados do maior para o menor e dimensão do buffer revista para 180 B, garantida por `_Static_assert` (ADR 0001).
2. **RF4 atualizado | RF1.** O sensor mostra antes de haver rede e, portanto, antes do SNTP. Resolução: o registo guarda o uptime com TIME_VALID = 0; o audit.log regista Boot: seq resumes at S e o par uptime↔UTC da sincronização, que permite reconstruir a hora. Os registos nunca são reescritos (ADR 0013).
3. **RF4 atualizado (`seq` persistente) | RF1 (período até 1 s).** Gravar o `seq` na flash a cada amostra desgastaria a NVS. Resolução: reserva por blocos de 64 (uma escrita por bloco); os saltos entre arranques ficam explicados no `audit.log` (ADR 0013).
4. **RF4 atualizado (pendentes nunca apagados) | capacidade do cartão.** Na v1.0 o registo era suspenso com o cartão cheio. Resolução: só se apagam segmentos totalmente confirmados; a 1 leitura/min um cartão de 1 GB aguenta anos sem rede (ADR 0012).
5. **RF4 atualizado (fila no cartão) | RF1 com o cartão ausente.** A amostragem continua, mas não há onde guardar. Resolução: as amostras são contadas como perdidas e o número é registado ao remontar o cartão; fica documentado que a garantia de não perda se refere à rede.
6. **RF7 atualizado (alteração em execução) | RF1 (período em curso).** Um novo período só teria efeito no fim do período antigo (até 3600 s). Resolução: o `config` publica `CONFIG_CHANGED` e o sensor reprograma a próxima amostra a partir da última (ADR 0011).
7. **RF7 atualizado (persistência atómica) | RF4 atualizado (mesmo cartão e barramento SPI).** A configuração e a fila escrevem no mesmo cartão. Resolução: acesso serializado pelo mutex do SPI (ADR 0002), ficheiros separados, gravação em `config.tmp` com `fsync` seguida de `rename`, e recuperação do `config.tmp` no arranque.
