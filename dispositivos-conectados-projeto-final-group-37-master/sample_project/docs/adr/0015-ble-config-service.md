# ADR 0015: Serviço GATT proprietário de configuração (RF9 v1.0)

* **Data:** 2026-11-25
* **Estado:** Aceite    
* **Requisitos associados:** RF9, RF10, RNF5, RNF6, RNF7

## Contexto
O RF9 exige um serviço proprietário que permita consultar e alterar, no mínimo, o período de amostragem, as credenciais Wi-Fi e o endereço do servidor. O enunciado exige ainda um campo de versão de formato nos valores das características proprietárias e que o UUID base conste do ficheiro de configuração. O RNF6 exige que as características que recebem credenciais não sejam legíveis.

## Decisão
1. **UUIDs construídos a partir do `ble_uuid_base` do config** (`E0C0DE00-0000-4000-8000-00000000040C`); as características usam `E0C0DE01` a `E0C0DE06`. O UUID de 128 bits vai na *scan response*, porque o anúncio já ocupa 21 dos 31 bytes.
2. **Características** (cada valor começa com 1 byte de versão de formato = 1):

| UUID | Valor | Acesso |
| :-- | :-- | :-- |
| `E0C0DE01` | período em s (`uint16` LE, 1–3600) | leitura / escrita |
| `E0C0DE02` | SSID (≤ 32) | leitura / escrita |
| `E0C0DE03` | palavra-passe (vazia ou 8–63) | **só escrita** |
| `E0C0DE04` | URI (`mqtt://` ou `ws://`, ≤ 127) | leitura / escrita |
| `E0C0DE05` | comando (`0x01` = aplicar a rede em espera) | só escrita |
| `E0C0DE06` | estado do provisionamento + resultado da última aplicação | leitura + notificação |
| `E0C0DE07` |  bloco power (escrita: "usb", "simulated" | leitura / escrita |

3. **Segurança (guião 6, Questão 10):** características de configuração com `*_ENC` e `WRITE_AUTHEN`; Security Manager com Passkey Entry (`BLE_HS_IO_DISPLAY_ONLY`), MITM, *bonding* e LE Secure Connections. Nesta versão a passkey é mostrada na consola. O ESS continua acessível sem emparelhamento.
4. **Os callbacks GATT não acedem ao cartão:** validam o valor (dimensão com `OS_MBUF_PKTLEN`, versão, intervalo) e colocam um comando numa fila. A `ble_task` executa o comando (`config_set_*`, com escrita no SD), para que uma escrita lenta não bloqueie a tarefa do NimBLE.
5. A palavra-passe nunca é registada (só o seu tamanho) e é apagada da memória depois de aplicada.
6. Os cabeçalhos internos (`ble_gap.h`, `ble_config.h`) passam a ser privados ao componente, substituindo as declarações `extern`.

## Alternativas consideradas
* **UUIDs escritos no código:** contrariam a exigência de constarem do ficheiro de configuração.
* **Gravar no SD dentro do callback GATT:** bloquearia a pilha BLE durante a escrita.
* **Um serviço separado só para o provisionamento:** duplicaria as mesmas características.

## Consequências
* As alterações do período aplicam-se de imediato (evento `CONFIG_CHANGED`, ADR 0011).
* O `config.c` passou a construir o JSON com o mutex do config tomado e a gravá-lo com `fsync` antes do `rename`, apagando o texto da memória a seguir, porque contém a palavra-passe.


## Atualização 2026-11-30
* A característica do URI aceita também `coaps://`. Uma configuração `coaps://` sem PSK no `config.json` é recusada.
* A identidade e a chave PSK do DTLS não são expostas pelo serviço GATT (RNF6'). Só podem ser definidas no ficheiro ou pela telemetria.


## Atualização 2026-12-06: RF9' cumprido
* A característica do URI (`E0C0DE04`) aceita `mqtt://`, `ws://`, `coap://` e `coaps://`.
* A passkey é aleatória (`esp_random()`) e aparece no TFT enquanto o emparelhamento decorre; o ecrã não escurece nesse período (ADR 0019).
* Só LE Secure Connections (`CONFIG_BT_NIMBLE_SM_SC_ONLY`). 
* Os *bonds* são persistentes (`CONFIG_BT_NIMBLE_NVS_PERSIST`): um telemóvel emparelhado não precisa de nova passkey depois de um reinício.