# ADR 0017: Confirmação de entrega e sinalização de pendentes por task notification (RF5', RF17)

* **Data:** 2026-11-27
* **Estado:** Aceite (transporte MQTT; o CoAP usa o mesmo caminho de confirmação com o RF12/RF14)
* **Requisitos associados:** RF5', RF17, RF4', RNF1, RNF2, RNF7

## Contexto
Na v1.0 a telemetria recebia as amostras do dispatcher (`q_telemetry`) e guardava-as num anel em RAM com 30 lugares. Uma amostra era dada como enviada logo que `esp_mqtt_client_publish()` devolvia um `msg_id`, o que só significa que a mensagem entrou no cliente MQTT, não que chegou ao broker. O evento `MQTT_EVENT_PUBLISHED` (o PUBACK) só apagava o bit `TX_ACTIVE`. Sem rede durante mais de 30 amostras, o anel deitava fora as mais antigas (`4002 Telemetry backlog full`); num reinício perdia-se tudo o que estava em RAM.

A v2.0 exige que:
* um registo só seja considerado entregue após confirmação explícita do transporte (PUBACK com QoS 1 em MQTT, ACK da mensagem CON em CoAP) e se mantenha pendente até lá (RF5');
* nenhuma leitura se perca por falta de rede e as leituras sejam entregues pela ordem de aquisição (RF17);
* o estado de entrega sobreviva a um reinício (RF4');
* a tarefa de telemetria não consulte periodicamente a fila persistente: a existência de pendentes deve ser-lhe comunicada por *task notification*, usada **exclusivamente como sinalização**, e a documentação deve distinguir sinalizar um evento de transportar os dados associados (secção 5 do enunciado).

A fila persistente no cartão (ADR 0012) e o `seq` monótono (ADR 0013) já existiam; faltava o consumidor que faz avançar o cursor de entrega.

## Decisão

### 1. A fila no cartão é a única fonte da telemetria
A telemetria deixa de subscrever o dispatcher e o anel em RAM é removido. Os registos são lidos com `storage_peek_pending()`, do mais antigo para o mais recente, e só a fila no cartão decide o que está pendente.

### 2. Sinalizar ≠ transportar
* **Sinal (*task notification*).** A telemetria regista-se com `storage_set_pending_listener()` e fica bloqueada em `ulTaskNotifyTake()`. O `storage` chama `xTaskNotifyGive()` depois de cada registo gravado com sucesso e no arranque, se houver pendentes. A notificação não transporta nenhum dado: diz apenas "há trabalho". A mesma notificação é usada pelo cliente MQTT para acordar a tarefa quando chega um PUBACK ou quando a ligação é (re)estabelecida.
* **Dados (API do `storage`).** O conteúdo dos registos é obtido pela API (`storage_peek_pending()`), que acede ao cartão com o mutex do SPI (ADR 0002). A confirmação é feita com `storage_ack_up_to(seq)`.

A separação garante que os dados têm uma única cópia autoritária (o cartão) e que o sinal pode ser repetido ou agregado sem consequências: se o `storage` gravar três registos antes de a telemetria acordar, as três notificações acumulam no contador da tarefa e uma única passagem de `peek` encontra os três.

### 3. Entrega confirmada por PUBACK, com uma janela de 4 registos
* Cada registo é publicado com QoS 1; a telemetria guarda a correspondência `msg_id` → `seq` numa tabela que só ela acede.
* Até 4 registos podem estar publicados à espera de PUBACK ao mesmo tempo (`TX_WINDOW`).
* O handler de eventos MQTT corre na tarefa do cliente esp-mqtt e é mantido curto: no `MQTT_EVENT_PUBLISHED` só coloca o `msg_id` numa fila (`s_ack_queue`) e notifica a telemetria. Não acede ao cartão nem ao mutex do SPI.
* A telemetria marca o registo como confirmado e chama `storage_ack_up_to(seq)` **apenas sobre uma sequência contínua de registos confirmados a partir do mais antigo**. Um PUBACK fora de ordem nunca dá como entregue um registo anterior que ainda não foi confirmado.
* `storage_ack_up_to()` grava o cursor em `cursor.dat` (slots A/B com CRC32, ADR 0012): o estado de entrega sobrevive a um reinício (RF4').

### 4. Perda de ligação e garantia *at-least-once*
* Quando a ligação cai, o que estava em voo não foi confirmado e continua pendente.
* No `MQTT_EVENT_CONNECTED` (e no `MQTT_EVENT_DELETED`, quando o cliente descarta uma mensagem sem PUBACK) a tabela de registos em voo é esquecida e o envio recomeça a partir do cursor, por ordem de `seq` (RF17).
* Se um PUBACK se perder, o registo é reenviado: o broker pode receber a mesma leitura duas vezes. O servidor reconhece o duplicado pelo `seq` (ADR 0013). A garantia é *pelo menos uma vez*; nenhuma leitura gravada é perdida por falta de rede.

### 5. Arranque do cliente sem *polling*
O cliente MQTT é iniciado no evento `IP_EVENT_STA_GOT_IP`, em vez de a tarefa verificar o bit `WIFI_UP` a cada 500 ms como na v1.0. A partir daí o esp-mqtt trata das religações.

## Alternativas consideradas
* **Fila de amostras do dispatcher para a telemetria (v1.0).** Os dados viajariam duas vezes (para o cartão e para a telemetria) e as duas cópias podiam divergir; a fila em RAM perde-se num reinício e tem capacidade limitada. Rejeitada: viola o RF17 e o RF4'.
* **Consultar periodicamente `storage_get_pending_count()`.** Proibido pela secção 5 do enunciado e acorda a tarefa sem trabalho, gastando energia (RNF8).
* **Semáforo binário ou event group como sinal.** Funcionariam, mas são objetos do kernel adicionais para um único consumidor. A *task notification* é dirigida à tarefa, não precisa de objeto próprio e, sendo um contador, não perde sinais quando há vários registos gravados seguidos.
* **`esp_event` como sinal.** Os handlers correm na tarefa do *event loop* e o evento é copiado; é adequado para avisos a vários interessados (como `CONFIG_CHANGED`, ADR 0011), não para um sinal frequente com um único destinatário.
* **Um registo de cada vez (*stop-and-wait*).** Mais simples, mas cada registo espera uma ida e volta ao broker, o que torna lenta a recuperação de um atraso grande depois de uma falha de rede. A janela de 4 mantém a ordem e a simplicidade (tabela pequena, confirmação cumulativa) e reduz esse tempo.
* **Confiar na *outbox* do esp-mqtt.** A *outbox* está em RAM e perde-se num reinício; seriam duas fontes de verdade sobre o que está entregue. O cartão continua a ser a única.
* **QoS 2.** Garantiria entrega exatamente uma vez, à custa de mais mensagens por registo. O RF5' pede PUBACK com QoS 1, e os duplicados são resolvidos pelo `seq`.
* **Gravar o cursor a cada PUBACK individual.** Uma escrita com `fsync` por registo. A confirmação cumulativa grava o cursor uma vez por grupo de registos confirmados, com menos ocupação do cartão e do barramento SPI.

## Consequências
* **Positivas:** cumpre o RF5' (entrega só com PUBACK), o RF17 (sem perdas por falta de rede, por ordem) e completa o RF4' (o cursor avança e persiste). A telemetria só acorda quando há trabalho (RNF1). O caminho "entregue → `storage_ack_up_to(seq)`" é independente do transporte: no CoAP (RF12/RF14), o ACK da mensagem CON chamará o mesmo caminho.
* **Negativas / cuidados:**
    * **Sem cartão microSD não há telemetria**, porque o cartão passou a ser a fila de entrega (conflito 5 da análise de impacto). A amostragem, o ecrã e o BLE continuam a funcionar.
    * O servidor pode receber duplicados e deve descartá-los pelo `seq`.
    * Cada confirmação grava o `cursor.dat` com o mutex do SPI, que é partilhado com o ecrã (ADR 0002 e 0004).
    * O LED amarelo (`TX_ACTIVE`) acende ao publicar e só apaga quando não há registos à espera de PUBACK.