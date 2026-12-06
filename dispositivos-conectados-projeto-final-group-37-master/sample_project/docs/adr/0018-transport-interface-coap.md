# ADR 0018: Interface de transporte e telemetria CoAP (RF12, RF5', RF14)

* **Data:** 2026-11-27
* **Estado:** Aceite para `coap://`.
* **Requisitos associados:** RF12, RF5', RF17, RNF1, RNF7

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
* **Retransmissão:** os parâmetros do RFC 7252 são fixados explicitamente na sessão: `ACK_TIMEOUT` = 2 s e `MAX_RETRANSMIT` = 4. Esgotadas as tentativas, a libcoap avisa (NACK). O registo continua pendente, o servidor é dado como em baixo e a sessão volta a ser tentada 10 s depois, reenviando a partir do cursor (RF17).
* **Uma só tarefa para a libcoap (`coap_io_task`).** A libcoap não é segura entre tarefas (`COAP_THREAD_SAFE` vem desligado). Todas as chamadas, incluindo `coap_io_process()`, que recebe pacotes e trata das retransmissões, correm nessa tarefa. O `send()` da telemetria só coloca uma cópia do registo numa fila para ela.
* **Sem ligação em UDP:** "ligado" significa que há Wi-Fi, que a sessão está criada e que o servidor não está dado como em baixo.
* Com `NSTART = 1` (RFC 7252), a libcoap só tem uma CON por confirmar de cada vez; as restantes da janela ficam na fila de espera da própria libcoap e saem pela ordem do `seq`.

### 3. Relógio da libcoap e sincronização SNTP
A libcoap mede as retransmissões com o relógio de parede (`CLOCK_REALTIME`, em `coap_time.c`) e fixa a origem desse relógio em `coap_startup()`. A sincronização SNTP faz esse relógio saltar de 1970 para a data real. Nos testes, uma CON criada antes do salto ficou "por confirmar" para sempre, sem retransmissão nem NACK; com `NSTART = 1`, bloqueou todos os envios seguintes (telemetria parada, LED amarelo fixo). Decisões:
* a libcoap (`coap_startup()` e contexto) só arranca depois do bit `TIME_SYNCED`. Se a hora não sincronizar em 15 s (rede sem internet), arranca na mesma e é **reiniciada por completo** (`coap_cleanup()`/`coap_startup()`) quando a sincronização chegar;
* **proteção:** se houver CON enviadas sem resposta nem NACK durante 120 s (mais do que `MAX_TRANSMIT_WAIT` ≈ 93 s), a libcoap é reiniciada. Em qualquer reinício os registos continuam pendentes no cartão;
* respostas e NACK de uma sessão já fechada (por exemplo, depois de uma queda de Wi-Fi) são ignorados, para não afetarem a sessão nova.

### 4. Servidor de teste (`tools/coap_server.py`)
Servidor CoAP mínimo em Python, só com a biblioteca padrão: responde a cada CON com um ACK que leva a resposta 2.04 (*piggybacked*, RFC 7252 5.2.1), com o mesmo token e Message ID. Uma CON repetida (mesma Message ID, porque o ACK se perdeu) recebe o mesmo ACK sem ser contada duas vezes (deteção de duplicados, RFC 7252 4.5). Assinala saltos e repetições de `seq`.

## Alternativas consideradas
* **MQTT e CoAP no mesmo `telemetry.c`, escolhidos com `if`.** Mistura a lógica de entrega com dois protocolos e torna o RF13 (troca em execução) difícil de fazer sem perdas. Rejeitada.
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
    * no Windows, o servidor de teste só recebe se a porta UDP 5683 estiver aberta na firewall, se não houver regras de bloqueio para o `python.exe` e se o hotspot estiver como rede privada.


## Atualização 2026-11-30: `coaps://` (RF12/RF15), troca de transporte em execução (RF13) e configuração pela telemetria (RF7')
Requisitos acrescentados a este ADR: RF13, RF15, RNF6'.

### 1. `coaps://` com DTLS-PSK
* O transporte CoAP aceita também `coaps://` (porta 5684 por omissão). A sessão é criada com `coap_new_client_session_psk2()` e `COAP_PROTO_DTLS`; a identidade e a chave vêm do `config.json` (`coap_psk_identity`, `coap_psk_key`, RF15). Sem SNI: o servidor é indicado por IP.
* A chave é copiada para o transporte só enquanto este está ativo e é apagada no `stop()`. Não aparece no log, no eco da configuração nem no GATT (RNF6').
* **Fim do handshake:** a libcoap 4.3.5 com MbedTLS **não emite `COAP_EVENT_DTLS_CONNECTED` do lado do cliente** quando o handshake termina (passa a sessão a `ESTABLISHED` sem evento). Nos testes, o servidor dava a sessão por estabelecida e o nó esperava pelo evento até desistir. O fim do handshake passou a ser detetado com `coap_session_get_state() == COAP_SESSION_STATE_ESTABLISHED`. Os eventos `DTLS_ERROR` e `DTLS_CLOSED` continuam a ser usados.
* Para `coaps://`, "ligado" só passa a verdadeiro depois do handshake. Sem resposta em 30 s, a sessão é fechada e tentada de novo 10 s depois; com a PSK errada, o servidor recusa o handshake e as leituras ficam pendentes no cartão.
* Um erro DTLS ou um NACK dentro de um *handler* da libcoap só marca a sessão para fechar (`s_drop_session`); o fecho é feito no ciclo da `coap_io_task`, fora da libcoap.

### 2. Troca de transporte em execução (RF13)
* A telemetria subscreve `CONFIG_EVENT` (ADR 0011). Quando o URI muda (ou a PSK, com o mesmo URI), a `telemetry_task`: pára o transporte atual, descarta a janela de envios sem confirmação e arranca o transporte do novo URI.
* O `stop()` dos transportes passou a ser **síncrono**: no CoAP, a `coap_io_task` termina a libcoap e sai antes de o `stop()` voltar; no MQTT, o cliente é destruído. Depois do `stop()` não há mais avisos do transporte antigo.
* **Sem perda de registos:** os pendentes estão no cartão e o cursor só avança com confirmação. Os registos que estavam em voo são reenviados pelo novo transporte (*at-least-once*; o servidor elimina duplicados pelo `seq`).
* A `telemetry_task` arranca sempre, mesmo sem URI válido, para poder iniciar o transporte quando a configuração chegar (BLE ou ficheiro).

### 3. Configuração recebida pela telemetria (RF7')
* `transport_callbacks_t` ganhou `on_command(data, len)` e o `start()` recebe o caminho de comando.
* **MQTT:** em cada ligação o nó subscreve `econode/1036/config/set` (QoS 1). Uma mensagem completa nesse tópico é entregue ao `config` com `config_submit_json()` (ver ADR 0011).
* **CoAP:** o nó é só cliente, por isso o servidor não lhe consegue enviar configuração. Fica para o recurso CoAP do nó que vai ser criado com o RF14 (Observe). Até lá, em CoAP a configuração muda por BLE.
* **Eco:** a cada ligação e a cada alteração, a telemetria envia o estado da configuração para `econode/1036/config/state` (MQTT) ou `/econode/1036/config/state` (POST CON). O eco não é um registo da fila: o seu identificador é tratado à parte e, se não for confirmado, volta a ser enviado.

### 4. Servidor de teste
* `tools/coap_server.py` passou a servir também `coaps://` com a opção `--key`, usando a biblioteca `python-mbedtls` (só tem versões compiladas para Windows até ao Python 3.12; com 3.13 ou mais recente usa-se `py -3.12`).
* O DTLS usa **um único socket UDP** e uma máquina de estados MbedTLS por cliente (IP:porta). A API de sockets da biblioteca abre um segundo socket na mesma porta por cliente, o que no Windows fazia os dados chegarem ao socket errado.
* Responde também a `/econode/1036/config/state` (eco); antes respondia 4.04 e o nó tratava isso como falha do servidor.
* Windows: regras de entrada UDP 5683 e 5684 e o hotspot como rede **Privada**.

### Consequências
* O RF12 fica completo (`coap://` e `coaps://`), o RF15 cumprido e o RF13 cumprido para mudanças de URI vindas de qualquer origem.
* O handshake DTLS acrescenta tempo à primeira mensagem de cada sessão; a medir no RF16 (tempo de restabelecimento).
* Configuração por CoAP depende do RF14.

## Atualização 2026-12-01: recurso observável no nó (RF14) e configuração por CoAP (RF7')
Requisitos acrescentados a este ADR: RF14, RF7'.
Estado: implementado, por validar na placa.

### Decisão
1. **O nó é também servidor CoAP**, no mesmo contexto da libcoap e na mesma `coap_io_task` do cliente: continua a haver uma única tarefa a usar a libcoap, sem mutex à volta da biblioteca.
2. **O esquema acompanha o URI de telemetria:** com `coap://` o nó escuta em UDP 5683; com `coaps://` escuta só em DTLS 5684, com a mesma PSK do `config.json` (`coap_context_set_psk2()`, *hint* `econode`). Assim, com `coaps://` não há nenhuma forma de aceder ao nó sem a chave (RF15).
3. **`/econode/1036/data`, observável (RFC 7641):**
    * `GET` devolve a leitura mais recente em JSON (o mesmo formato da telemetria); `5.03` se ainda não houver leituras;
    * `GET` com `Observe: 0` regista o cliente (a libcoap trata da opção Observe e do número de sequência das notificações);
    * cada leitura nova chama `coap_resource_notify_observers()`. As notificações são **CON** (`COAP_RESOURCE_FLAGS_NOTIFY_CON`): cada uma tem ACK e retransmissão, e um observador que deixa de responder é removido pela libcoap;
    * funciona com o servidor de telemetria em baixo: as notificações não dependem da fila do cartão.
4. **`/econode/1036/config`:**
    * `PUT` com JSON entra no mesmo `config_submit_json()` do MQTT (validação e ensaio de 60 s do ADR 0011). Responde `2.04` quando a mensagem é aceite para validação; o resultado (`applied`, `rejected` com o motivo) fica no eco;
    * `GET` devolve o eco (`config_build_echo()`), sem segredos (RNF6').
5. **Origem das leituras:** o dispatcher tem um novo consumidor, `live` (ver ADR 0003). A `telemetry_task` fica só com a mais recente e passa-a ao transporte por `transport_t.live()` (NULL no MQTT). O CoAP copia-a para uma fila de 2 posições lida pela `coap_io_task`; se estiver cheia, descarta-se a mais antiga.
6. Sem sessão cliente, a `coap_io_task` continua a chamar `coap_io_process()` para servir os observadores: espera até 2 s em repouso (`IDLE_WAIT_MS`, RF11) e 200 ms com envios em curso (`IO_WAIT_MS`).

### Alternativas consideradas
* **Tarefa própria para o servidor CoAP.** Duas tarefas a usar a mesma libcoap obrigariam a proteger todas as chamadas; a libcoap não é segura entre tarefas.
* **Notificações NON.** Mais leves, mas o nó não saberia se o observador as recebeu nem quando o remover.
* **Endpoint `coap://` sempre aberto, mesmo com `coaps://`.** Deixaria a configuração alterável sem PSK.

### Consequências
* Com `coap://`, o `PUT /config` não tem autenticação: qualquer pessoa na rede pode mudar a configuração. Para demonstração e para uso real deve usar-se `coaps://`.
* As notificações saem do nó para a porta do cliente: no PC, a firewall tem de deixar entrar UDP para o programa cliente.
* Mais RAM por observador e por sessão DTLS de servidor.
* `CONFIG_COAP_SERVER_SUPPORT=y` no `sdkconfig.defaults`.
* Cliente de teste: `tools/coap_client.py` (`observe`, `get`, `put`, com `coap://` ou `coaps://` e `--key`).

## Atualização 2026-12-06: confirmação do servidor por ping CoAP

### Contexto
Em UDP, criar a sessão não prova que o servidor existe. O nó chamava `on_connected()` assim que a sessão era criada: sem servidor, o ecrã mostrava `SRV`, o `audit.log` registava 4000 e o LED ficava amarelo durante ~66–93 s, até as retransmissões se esgotarem; depois repetia o ciclo a cada ~75 s.

### Decisão
* Com a sessão pronta (e, em `coaps://`, com o handshake terminado), o nó envia um **ping CoAP** (CON vazio, RFC 7252 §4.3, `coap_session_send_ping()`). Só a resposta (RST, recebida como `COAP_NACK_RST`, ou um ACK vazio, recebido pelo *pong handler*) chama `on_connected()`.
* Sem resposta depois das retransmissões, o servidor é dado como em baixo e a sessão é tentada de novo 10 s depois. Não é enviada nenhuma leitura enquanto o servidor não responde.
* O servidor de teste responde ao ping com RST. Antes respondia com um ACK com 4.04, que a libcoap não aceita como resposta a uma mensagem vazia.
* O servidor de teste funciona se o hotspot estiver como rede privada 

### Consequências
* Sem servidor, o ecrã mostra `WF`, o LED fica verde e o `audit.log` não regista ligações falsas.
* A deteção de um servidor ausente continua a demorar o tempo das retransmissões (~45–93 s).
* Em `coaps://` o ping é redundante, porque o handshake já prova que o servidor existe, mas não tem custo relevante.

### Escoamento do atraso
* A `coap_io_task` espera até 2 s em `coap_io_process()` quando não há nada em voo (`IDLE_WAIT_MS`, RF11). Com um atraso grande, isso fazia cada janela de 4 registos esperar até 2 s pela seguinte (~2 leituras/s).
* Passa a usar a espera curta (200 ms, `IO_WAIT_MS`) também quando há pendentes no cartão **e** o servidor responde (`s_reachable`). Com o servidor em baixo, ou sem pendentes, mantém os 2 s, para não acordar o CPU sem necessidade (RNF8).