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