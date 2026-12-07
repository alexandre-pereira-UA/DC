# Evidências — RNF1 (código modular, tarefas FreeRTOS sem bloqueio)

Cada funcionalidade corre na sua própria tarefa FreeRTOS: sensor, distribuição das leituras, ecrã,
cartão, telemetria, Wi-Fi, BLE, LED, `backlight` e configuração. A comunicação faz-se por Message
Buffer, filas, *event groups* e notificações, nunca por variáveis partilhadas sem proteção nem por
*polling* (ADR 0001, 0003, 0006, 0011, 0017). A prova de que nenhuma tarefa bloqueia as outras é o nó
continuar a funcionar quando uma das partes falha.

## Ficheiros desta pasta
| Ficheiro | O que mostra |
|---|---|
| [`NoSDCard-Sampling.png`](NoSDCard.png) | Cartão ausente: o `storage` tenta remontar (`Remount attempt failed`) e, em simultâneo, o sensor continua a ler (`DHT20: seq=22093`) e o ecrã a reagir |
| [`Provisioning-Sampling.png`](Provisioning.png) | Credenciais recusadas: o Wi-Fi entra em provisionamento e tenta de novo; o `backlight` e o sensor continuam (`DHT20: seq=22096`) |

## Evidências noutras pastas
| Situação | Ficheiro |
|---|---|
| Sem sensor | [`../RF1-RF2/DHT20.mp4`](../RF1-RF2/DHT20.mp4), [`../RF1-RF2/Error-DHT20.png`](../RF1-RF2/Error-DHT20.png) |
| Sem ecrã | [`../RF1-RF2/NoTFT.mp4`](../RF1-RF2/NoTFT.mp4) |
| Sem cartão | [`../RF1-RF2/Start-NoSDCard.mp4`](../RF1-RF2/Start-NoSDCard.mp4), [`../RF1-RF2/SD-Out-In.png`](../RF1-RF2/SD-Out-In.png) |
| Sem rede | [`../RF17-RF18-RNF2/Pending-UP.mp4`](../RF17-RF18-RNF2/Pending-UP.mp4), [`../RF17-RF18-RNF2/Stored.png`](../RF17-RF18-RNF2/Stored.png) |
| Estrutura modular | [`../RNF7/`](../RNF7/) |

## Teste — Falha de uma parte com o resto a correr
| Campo | Valor |
|---|---|
| Procedimento | Com o nó a funcionar, provocar uma falha de cada vez: retirar o cartão, desligar o sensor, desligar o ecrã, desligar o hotspot. |
| Resultado | Em todos os casos só a parte afetada assinala o erro; as outras tarefas continuam (amostragem, gravação, ecrã, BLE, telemetria) e a parte afetada recupera sozinha quando volta. |
