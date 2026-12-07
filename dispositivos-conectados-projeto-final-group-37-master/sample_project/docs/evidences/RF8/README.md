# Evidências de validação — RF8

> Esta pasta também evidencia o **RNF2** (o BLE continua a funcionar sem Wi-Fi nem servidor) e o **RNF4** (estado `B:ADV`/`B:CONN` no ecrã).

## Evidências
* Imagens ([`Ble_Adv.jpeg`](Ble_Adv.jpeg)) / ([`Ble_Connect.jpeg`](Ble_Connect.jpeg)).
* Vídeo curto do comportamento ([`notification.mp4`](notification.mp4)).


## Teste 1: Descoberta, Leitura e Notificações no nRF Connect
| Campo | Valor |
|---|---|
| Teste | Anúncio BLE, ligação com telemóvel, leitura imediata e receção contínua de notificações. |
| Procedimento | 1. Ligar a placa e confirmar que o ecrã TFT mostra `B:ADV`.<br>2. Abrir a app *nRF Connect* no telemóvel e procurar pelo dispositivo `EcoNode-1036`.<br>3. Ligar ao nó e abrir o serviço *Environmental Sensing* (`0x181A`).<br>4. Testar o botão de leitura nas características `0x2A6E` e `0x2A6F` e comparar com o TFT.<br>5. Ativar as notificações e observar as atualizações automáticas. |
| Resultado obtido 1 | O telemóvel encontrou o dispositivo `EcoNode-1036` com o serviço `0x181A` anunciado antes mesmo de ligar. |
| Resultado obtido 2 | Ao ligar o telemóvel, a barra superior do ecrã TFT mudou de imediato de `B:ADV` para `B:CONN`. |
| Resultado obtido 3 | As leituras manuais de temperatura e humidade coincidiram com os valores apresentados no ecrã TFT. |
| Resultado obtido 4 | Com as notificações ativas, o telemóvel atualizou sozinho os valores a cada 2 segundos ao ritmo da amostragem. |

## Teste 2: Desconexão e Recuperação de Anúncio
| Campo | Valor |
|---|---|
| Teste | Desligar o cliente Bluetooth no telemóvel e verificar o retorno ao modo de anúncio. |
| Requisitos validados | RF8, RF2 |
| Procedimento | 1. Com o telemóvel ligado (`B:CONN`), carregar em *Disconnect* na app *nRF Connect*.<br>2. Verificar a reação no ecrã TFT e voltar a procurar o nó no scanner BLE. |
| Resultado obtido 1 | O ecrã TFT regressou imediatamente para `B:ADV`. |
| Resultado obtido 2 | O nó voltou a ficar visível no telemóvel pronto para nova ligação sem perder amostras no SD ou bloquear outras tarefas. |

## Observações
* **Independência de Rede (RNF2):** O serviço BLE manteve-se funcional independentemente de o Wi-Fi ou o servidor MQTT estarem ligados ou desligados.