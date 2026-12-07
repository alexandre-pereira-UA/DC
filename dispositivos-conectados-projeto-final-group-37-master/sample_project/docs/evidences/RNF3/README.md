# Evidências — RNF3 (tempo de resposta adequado)

Num nó de monitorização com amostragem de 60 s, a resposta é adequada se cada leitura for gravada e
entregue muito antes da leitura seguinte, e se as alterações de configuração forem aplicadas de
imediato. Os tempos medem-se pelos instantes do monitor (ms desde o arranque).

## Medições (tiradas das capturas de outras pastas)
| Caminho | Instantes no monitor | Tempo |
|---|---|---|
| Leitura → gravada no cartão | `DHT20: seq=20861` (1 706 834) → `Stored seq 20861` (1 706 844) | **10 ms** |
| Gravada → enviada | `Stored` (1 706 844) → `Sent seq 20861 … over CoAP` (1 706 854) | **10 ms** |
| Enviada → entrega confirmada | `Sent` (1 706 854) → `Delivered up to seq 20861` (1 708 764) | **1,9 s** |
| Escrita BLE → configuração aplicada | `Write on characteristic 7` (371 434) → `Power: USB …` (371 474) | **40 ms** |

Fontes: [`../RF1-RF2/SD-Out-In.png`](../RF1-RF2/SD-Out-In.png) e [`../RF19/USB-URI.png`](../RF19/USB-URI.png).

## Análise
* Uma leitura fica gravada em 10 ms e confirmada pelo servidor em ~2 s: ~3 % do período de 60 s.
* No CoAP, a maior parte dos 1,9 s é a espera da tarefa em repouso (até 2 s, `IDLE_WAIT_MS`), uma escolha de energia (RF11); a mensagem e o ACK demoram milissegundos.
* As alterações por BLE são aplicadas em dezenas de ms e o período novo entra em vigor na leitura seguinte.
* Sem rede, a resposta local (ecrã, cartão, BLE) não muda (RNF2).

## Para repetir
No monitor, procurar a mesma `seq` nas linhas `DHT20`, `Stored`, `Sent` e `Delivered` e subtrair os instantes.
