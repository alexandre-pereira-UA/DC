# ADR 0011: Aviso de alteração de configuração por `esp_event` e reprogramação da amostragem

* **Data:** 2026-11-20
* **Estado:** Aceite
* **Requisitos associados:** RF1, RNF1, RNF5, RNF7 (base para o RF7' e o RF13 da v2.0)

## Contexto
A `sensor_task` lia o período da configuração em cada ciclo, mas dormia com `xTaskDelayUntil()` usando o período anterior: uma alteração de 3600 s para 10 s só tinha efeito até uma hora depois. O diagrama v1.0 previa um "contador `config_version`" como aviso de alteração, mas em `config.c` o `config_version` é a versão de formato do ficheiro (é rejeitado se for diferente de 1), por isso esse aviso nunca existiu. Existia ainda `dht20_set_period()`, sem uso, que guardava uma cópia local do período.

## Decisão
1. O módulo `config` publica `CONFIG_EVENT` / `CONFIG_EVENT_CHANGED` no event loop por omissão depois de cada `config_set_*()` bem-sucedido. O event loop passa a ser criado em `app_main`, logo a seguir à NVS.
2. O sensor regista um *handler* para esse evento que apenas faz `xTaskNotifyGive()` à `sensor_task` (só sinal, sem dados).
3. A `sensor_task` espera com `ulTaskNotifyTake()` e timeout igual ao tempo até à próxima amostra. Quando é notificada, recalcula a próxima amostra como "última amostra + novo período"; se esse instante já passou, amostra de imediato.
4. O agendamento não acumula deriva: a próxima amostra é calculada a partir da anterior planeada e não do fim da medição.
5. Removido `dht20_set_period()` e a variável `s_sampling_period_sec`.

## Alternativas consideradas
* **Manter `xTaskDelayUntil()`:** simples, mas a alteração só tem efeito no fim do período antigo.
* **Ler periodicamente um contador de geração:** obrigaria o sensor a acordar sem trabalho (RNF1).
* **Chamada direta do `config` ao sensor:** acoplaria o `config` a um consumidor concreto (RNF7).

## Consequências
* O `config` não conhece quem está interessado nas alterações: `wifi_manager` e `telemetry` poderão subscrever o mesmo evento (reconfiguração em execução e troca de transporte na v2.0).
* O `config_version` mantém o significado de versão de formato. Um contador de geração, se for necessário, é um campo separado.
* `config`, `sensor` e `main` passam a depender de `esp_event`.


## Atualização 2026-11-30: configuração em execução a partir de duas origens (RF7')
Requisitos acrescentados a este ADR: RF7', RF13, RNF6'.

### Decisão
1. **Uma só forma de alterar a configuração.** BLE (`config_set_*()`) e telemetria (`config_submit_json()`) passam pelo mesmo caminho: copiar a configuração atual, alterar a cópia, validar, gravar e só então substituir a configuração em RAM e publicar `CONFIG_EVENT_CHANGED`. Se a gravação falhar, nada muda.
2. **Validação antes de aplicar.** Uma mensagem da telemetria é aplicada por inteiro ou recusada por inteiro: JSON inválido, chave desconhecida, valor fora do intervalo, campos de identidade (`node_id`, `telemetry_topic`, `ble_uuid_base`, só de leitura) ou `coaps://` sem PSK. O ficheiro lido no arranque mantém a regra da v1 (um campo inválido fica com o valor por omissão).
3. **`config_task`.** A mensagem recebida é copiada para uma fila e tratada pela `config_task` (prioridade 2). O *handler* do MQTT não grava no cartão nem espera pelo mutex do SPI. A mesma tarefa controla o prazo de reversão.
4. **Gravação atómica** (sem alteração): `.tmp` + `fsync` + `rename`; no arranque, um `.tmp` completo sem `config.json` é recuperado.
5. **Reversão em 60 s.** Quando muda a parte de rede (SSID, password, URI, identidade ou chave PSK) e existe uma rede anterior:
    * a última configuração confirmada é gravada em `config.bak` (também de forma atómica) antes da nova;
    * a telemetria chama `config_network_confirmed()` quando liga ao servidor: o `config.bak` é apagado;
    * se em 60 s não houver ligação, só a parte de rede volta ao `config.bak` (as outras alterações, como o período, mantêm-se), com `CONFIG_EVENT_CHANGED`;
    * se houver um corte de energia durante o ensaio, o `config.bak` encontrado no arranque inicia um novo ensaio de 60 s;
    * no primeiro provisionamento não há ensaio, porque não há rede anterior para onde voltar.
6. **Eco.** `config_build_echo()` devolve o estado corrente sem segredos (`wifi_pass_set`, `coap_psk_set` em vez dos valores, RNF6'), se há ensaio em curso e o resultado da última alteração (`applied`, `unchanged`, `rejected` com o motivo, `confirmed`, `rolled_back`). Um novo evento `CONFIG_EVENT_STATE` pede o eco quando muda só esse resultado.
7. Novos códigos no `audit.log`: 7005 aplicada pela telemetria, 7006 recusada, 7007 início do ensaio, 7008 confirmada, 7009 revertida.

### Alternativas consideradas
* **Validar e gravar no *handler* do MQTT.** Bloquearia o cliente MQTT durante a escrita no cartão (com o SPI partilhado com o ecrã).
* **Reverter a configuração inteira.** Perderia alterações que nada têm a ver com a rede (por exemplo, o período enviado durante o ensaio).
* **Guardar a configuração anterior só em RAM.** Um corte de energia durante o ensaio deixaria o nó preso numa rede que não funciona.

### Consequências
* O `config` passa a ter uma tarefa e a depender de `esp_timer`.
* A configuração deixa de poder ser alterada em execução sem cartão SD (não há persistência).
* O `config.json` no cartão contém a password e a PSK: o ficheiro não é uma interface do nó, mas não pode ir para o repositório.

## Atualização 2026-12-01
* A configuração pelo canal de telemetria passa a existir também em CoAP: `PUT /econode/1036/config` entra no mesmo `config_submit_json()` (ver ADR 0018). O RF7' deixa de depender do transporte ativo.
* O `wifi_manager` reage a `CONFIG_CHANGED` (versão do RF10): uma mudança de SSID ou password em execução, e a reversão do ensaio de 60 s, mudam de facto a rede a que o nó está ligado.

## Atualização 2026-12-06: cartão inserido depois do arranque
* Sem cartão no arranque não há `config.json`, e o nó entra em provisionamento. As alterações em execução são recusadas (`ESP_ERR_INVALID_STATE`), porque não há onde as gravar.
* Quando o `storage` volta a montar o cartão, chama `config_sd_available()`. Se o nó arrancou sem cartão, a `config_task` (`CMD_RELOAD`) lê o `config.json` e publica `CONFIG_EVENT_CHANGED`: o Wi-Fi liga-se sem reiniciar e o provisionamento termina ao obter IP. Novo código no `audit.log`: 7010.
* O UUID do BLE continua a ser o do arranque (valor por omissão) até ao próximo reinício.