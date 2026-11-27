# ADR 0018: Interface de transporte e telemetria CoAP (RF12, RF5', RF14)

* **Data:** 2026-11-27
* **Estado:** Aceite para `coap://`. `coaps://` (DTLS-PSK, RF15), troca de transporte em execução (RF13) e recurso observável (RF14) ficam para a fase seguinte.
* **Requisitos associados:** RF12, RF5', RF13, RF14, RF17, RNF1, RNF7

## Contexto
O RF12 exige telemetria sobre CoAP (`coap://` e `coaps://`) em acréscimo ao MQTT (`mqtt://`, `ws://`), e o RF13 exige que o protocolo seja escolhido apenas pelo URI da configuração, incluindo a troca em execução sem perda de pendentes. O RF5' define "entregue" por transporte: PUBACK com QoS 1 em MQTT, ACK da mensagem CON em CoAP.

Depois do ADR 0017, o `telemetry.c` continha duas coisas misturadas: a lógica de entrega (fila no cartão, janela de registos em voo, `storage_ack_up_to`), que é igual para qualquer protocolo, e o cliente MQTT. Acrescentar o CoAP no mesmo ficheiro obrigaria a espalhar `if (mqtt) … else …` por toda a lógica de entrega.

## Decisão

### 1. Interface de transporte (`transport.h`, privada do componente `telemetry`)
* O **`telemetry.c`** fica com tudo o que não depende do protocolo: lê os pendentes do cartão, mantém a janela de até 4 registos em voo, associa o identificador de cada envio ao `seq` e chama `storage_ack_up_to()` (ADR 0017). Não inclui nenhum cabeçalho de MQTT nem de CoAP.
* Um **transporte** só sabe arrancar, parar e enviar um registo, e avisa a telemetria do que aconteceu:

  | Função | MQTT (`transport_mqtt.c`) | CoAP (`transport_coap.c`) |
  | :-- | :-- | :-- |
  | `handles(uri)` | `mqtt://`, `ws://` | `coap://` |
  | `send()` devolve | `msg_id` | token do pedido |
  | `on_delivered(id)` | PUBACK (QoS 1) | resposta 2.xx no ACK da CON |
  | `on_lost(id)` | mensagem descartada sem PUBACK | retransmissões esgotadas (NACK) |
  | `on_connected` / `on_disconnected` | ligação ao broker | sessão pronta / servidor dado como em baixo |

* O `telemetry_start()` escolhe o transporte pelo esquema do URI. O RF13 (troca em execução) usa o `stop()` do transporte atual e o reenvio a partir do cursor que já existe.
* Os avisos correm na tarefa do transporte e são curtos: só colocam o identificador numa fila e notificam a telemetria (mesmo padrão do ADR 0017). Nenhum transporte acede ao cartão.

### 2. Transporte CoAP com libcoap (`espressif/coap`)
* Cada registo é um **POST confirmável (CON)** para `/econode/1036/data` (o mesmo caminho do tópico MQTT), com o mesmo JSON do MQTT e `Content-Format: application/json`.
* O **token** tem 4 bytes e é o identificador que a telemetria associa ao `seq`. A resposta é reconhecida pelo token, independentemente da Message ID.
* **Entrega:** só a resposta 2.xx com esse token conta como entregue (RF5'). Um ACK vazio apenas confirma a receção; nesse caso espera-se a resposta separada. Uma resposta 4.xx/5.xx mantém o registo pendente.
* **Retransmissão (RF14):** os parâmetros do RFC 7252 são fixados explicitamente na sessão: `ACK_TIMEOUT` = 2 s e `MAX_RETRANSMIT` = 4. Esgotadas as tentativas, a libcoap avisa (NACK). O registo continua pendente, o servidor é dado como em baixo e a sessão volta a ser tentada 10 s depois, reenviando a partir do cursor (RF17).
* **Uma só tarefa para a libcoap (`coap_io_task`).** A libcoap não é segura entre tarefas (`COAP_THREAD_SAFE` vem desligado). Todas as chamadas, incluindo `coap_io_process()`, que recebe pacotes e trata das retransmissões, correm nessa tarefa. O `send()` da telemetria só coloca uma cópia do registo numa fila para ela.
* **Sem ligação em UDP:** "ligado" significa que há Wi-Fi, que a sessão está criada e que o servidor não está dado como em baixo.
* Com `NSTART = 1` (RFC 7252), a libcoap só tem uma CON por confirmar de cada vez; as restantes da janela ficam na fila de espera da própria libcoap e saem pela ordem do `seq`.

### 3. Relógio da libcoap e sincronização SNTP
A libcoap mede as retransmissões com o relógio de parede (`CLOCK_REALTIME`, em `coap_time.c`) e fixa a origem desse relógio em `coap_startup()`. A sincronização SNTP faz esse relógio saltar de 1970 para a data real. Nos testes, uma CON criada antes do salto ficou "por confirmar" para sempre, sem retransmissão nem NACK; com `NSTART = 1`, bloqueou todos os envios seguintes (telemetria parada, LED amarelo fixo). Decisões:
* a libcoap (`coap_startup()` e contexto) só arranca depois do bit `TIME_SYNCED`. Se a hora não sincronizar em 15 s (rede sem internet), arranca na mesma e é **reiniciada por completo** (`coap_cleanup()`/`coap_startup()`) quando a sincronização chegar;
* **proteção:** se houver CON enviadas sem resposta nem NACK durante 120 s (mais do que `MAX_TRANSMIT_WAIT` ≈ 93 s), a libcoap é reiniciada. Em qualquer reinício os registos continuam pendentes no cartão;
* respostas e NACK de uma sessão já fechada (por exemplo, depois de uma queda de Wi-Fi) são ignorados, para não afetarem a sessão nova.

### 4. Servidor de teste (`tools/coap_server.py`)
Servidor CoAP mínimo em Python, só com a biblioteca padrão: responde a cada CON com um ACK que leva a resposta 2.04 (*piggybacked*, RFC 7252 §5.2.1), com o mesmo token e Message ID. Uma CON repetida (mesma Message ID, porque o ACK se perdeu) recebe o mesmo ACK sem ser contada duas vezes (deteção de duplicados, RFC 7252 §4.5). Assinala saltos e repetições de `seq`.

## Alternativas consideradas
* **MQTT e CoAP no mesmo `telemetry.c`, escolhidos com `if`.** Mistura a lógica de entrega com dois protocolos e torna o RF13 (troca em execução) difícil de fazer sem perdas. Rejeitada.
* **Mensagens NON (não confirmáveis).** Menos tráfego, mas não há confirmação: violaria o RF5' e o RF14.
* **Compilar a libcoap com `COAP_THREAD_SAFE` e chamá-la da tarefa de telemetria.** Possível, mas a opção vem desligada e acrescenta *locks* internos; uma tarefa dedicada é o mesmo padrão do esp-mqtt e mantém a libcoap isolada.
* **Usar o relógio monotónico na libcoap.** Exigiria alterar a biblioteca. Arrancar a libcoap depois da sincronização resolve o problema sem a modificar.
* **CBOR em vez de JSON.** Menos bytes por leitura, mas o mesmo JSON nos dois transportes torna a comparação do RF16 justa. Pode ser avaliado no RF16.
* **Servidor com `aiocoap` ou com o `coap-server` da libcoap.** O `aiocoap` precisa de IPv6 no transporte por omissão e o transporte alternativo não aceita escutar em todos os endereços; o `coap-server` não tem versão Windows simples. Para `coaps://` (RF15) será necessário um servidor com DTLS-PSK (por exemplo, o `coap-server` da libcoap em WSL).

## Consequências
* **Positivas:** o RF12 (`coap://`) e a parte CoAP do RF5' ficam cumpridos com a mesma lógica de entrega do MQTT; as leituras feitas com o servidor em baixo são entregues depois, por ordem (RF17). O ACK, o token e a retransmissão do RF14 ficam tratados explicitamente. Acrescentar `coaps://` é só um novo tipo de sessão no mesmo transporte.
* **Negativas / cuidados:**
    * a libcoap e o MbedTLS com DTLS aumentam o binário (a confirmar com `idf.py size` contra a partição `factory` de 3 MB);
    * a recuperação depois de uma falha não é imediata: até ~93 s de retransmissões e 10 s de espera antes de tentar de novo;
    * com `NSTART = 1`, uma CON perdida atrasa as seguintes, o que é o comportamento pedido pelo RFC 7252;
    * no Windows, o servidor de teste só recebe se a porta UDP 5683 estiver aberta na firewall, se não houver regras de bloqueio para o `python.exe` e se o hotspot estiver como rede privada (ver README).