# ADR 0016: Provisionamento em campo por BLE (RF10)

* **Data:** 2026-11-25
* **Estado:** Aceite
* **Requisitos associados:** RF10, RF3, RNF2, RNF5, RNF7

## Contexto
O RF10 exige que, na ausência de configuração de rede válida, o nó entre em modo de provisionamento, aceite a configuração por BLE e a persista no cartão. É preciso decidir quando o nó entra e sai desse modo, como se evita aplicar uma configuração incompleta e como se distingue uma configuração errada de uma rede temporariamente indisponível.

## Decisão
1. **Entrada em provisionamento:**
   * no arranque, sem configuração de rede válida (SSID vazio ou URI sem esquema `mqtt://`/`ws://`);
   * em funcionamento, depois de **3 recusas seguidas das credenciais** pelo AP (motivos `AUTH_FAIL`, `4WAY_HANDSHAKE_TIMEOUT`, `HANDSHAKE_TIMEOUT`, `MIC_FAILURE`).
   * AP ausente ou fora de alcance (`NO_AP_FOUND` e outros) **não** conta: o nó continua a tentar ligar (RNF2).
2. **Durante o provisionamento** a amostragem, o cartão, o ecrã e o ESS continuam; o Wi-Fi não tenta ligar; o LED alterna azul com a cor do estado de base (ADR 0006)(verde-azul)(vermelho-azul).
3. **Configuração em espera:** SSID, palavra-passe e URI recebidos pelo serviço do RF9 (ADR 0015) ficam em espera até ao comando "aplicar". Só então são validados, gravados no `config.json` (`config_set_network()`) e anunciados com `CONFIG_CHANGED`.
4. **Aplicação sem reiniciar:** o `wifi_manager` reage ao `CONFIG_CHANGED` e liga-se à rede nova com `esp_wifi_set_config()` + `esp_wifi_connect()`, desligando primeiro a ligação anterior se existir.
5. **Saída:** quando obtém IP e a configuração de rede está completa. O estado (à espera / a ligar / ligado / falhou / sem rede) é publicado na característica `E0C0DE06`, derivado dos bits do `system_status`.
6. **Telemetria:** o cliente MQTT é criado quando o Wi-Fi está ligado e o URI é válido (`esp_mqtt_client_init` + `start`), o que inclui um URI recebido por provisionamento.

## Alternativas consideradas
* **Aplicar cada valor logo que é escrito:** o nó tentaria ligar-se com um SSID novo e a palavra-passe antiga.
* **Reiniciar a placa depois de gravar:** mais simples, mas corta a ligação BLE e interrompe a amostragem.
* **Entrar em provisionamento em qualquer falha de ligação:** um corte de rede normal obrigaria a reconfigurar o nó.

## Consequências
* **Limitação até ao RF13 (v2.0):** se o URI mudar com o cliente MQTT já ligado, a mudança só tem efeito no arranque seguinte.
* Nesta versão a palavra-passe fica no `config.json` em claro; a passagem para NVS cifrado é o RNF6' da v2.0.
* A passkey é mostrada apenas na consola até ao RF9' (TFT), o que limita o provisionamento no terreno sem computador.

## Atualização 2026-11-30
* A configuração de rede aplicada pelo BLE (`config_set_network()`) passa pelo ensaio de 60 s do ADR 0011: se não ligar ao servidor, volta à rede anterior. No primeiro provisionamento não há rede anterior e não há ensaio.

## Atualização 2026-12-06
* A configuração de rede é válida com qualquer esquema suportado: `mqtt://`, `ws://`, `coap://` ou `coaps://`.
* A limitação "mudança de URI só no arranque seguinte" deixou de existir: a troca é feita em execução (RF13, ADR 0018).
* A passkey aparece no TFT (ADR 0015), por isso o provisionamento no terreno já não precisa de computador.
* Sem cartão no arranque, o nó entra em provisionamento. Inserido o cartão, o `config.json` é lido e o nó liga-se sem reiniciar (ADR 0011).