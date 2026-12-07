# Evidências — RF3 (LED de estado) e RF10 (provisionamento)

> Esta pasta também evidencia o **RNF4** (estado do nó visível de relance pelo LED).

O LED RGB (WS2812, GPIO8) mostra o estado do nó a partir do `system_status` (ADR 0006), por esta ordem
de prioridade: **vermelho** = erro (sensor, cartão ou cartão cheio), **amarelo** = leituras em
transmissão à espera de confirmação, **azul a piscar** = provisionamento, **verde** = normal.
O brilho foi reduzido a 25 % (`LED_BRIGHTNESS_PCT`) para poupar energia, mantendo as cores (ADR 0019).

Sem uma configuração de rede válida, ou quando o ponto de acesso recusa as credenciais, o nó entra em
**provisionamento** (RF10): continua a amostrar e a gravar, anuncia por BLE e aceita SSID, password e URI
pelo serviço de configuração (ADR 0016).

## Ficheiros
| Ficheiro | Requisito | O que mostra |
|---|---|---|
| [`Colors_LED.mp4`](Colors_LED.mp4) | RF3 | Auto-teste das 4 cores no arranque e depois o LED vermelho por falta do DHT20; verde quando o sensor volta |
| [`Provisioning.mp4`](Provisioning.mp4) | RF10, RF3 | Entrada em provisionamento (LED azul a piscar) e configuração por BLE |
| [`Provisioning-Error.mp4`](Provisioning-Error.mp4) | RF10 | Credenciais recusadas pelo ponto de acesso: o nó passa a provisionamento |
| [`Provisioning-SlowRetry.mp4`](Provisioning-SlowRetry.mp4) | RF10 | Em provisionamento, o nó volta a tentar as credenciais guardadas a cada 30 s |

## Teste 1 — Cores do LED
| Campo | Valor |
|---|---|
| Procedimento | 1. Arrancar sem o DHT20 ligado.<br>2. Observar o LED.<br>3. Ligar o sensor. |
| Resultado | No primeiro segundo o LED percorre verde, amarelo, azul e vermelho (auto-teste). Depois fica vermelho por falta do sensor; ao ligar o sensor passa a verde sem reiniciar. Em cada envio pisca a amarelo até à confirmação. |

## Teste 2 — Provisionamento
| Campo | Valor |
|---|---|
| Procedimento | 1. Arrancar com credenciais erradas (ou sem rede configurada).<br>2. Observar o LED e o ecrã.<br>3. No nRF Connect, emparelhar e escrever SSID, password e URI e o comando de aplicar. |
| Resultado | O nó entra em provisionamento (LED azul a piscar) sem parar a amostragem. A nova configuração fica 60 s em teste e é confirmada quando o servidor responde (RF7'). |

## Observações
* Com o nó em provisionamento, as credenciais guardadas continuam a ser tentadas a cada 30 s: se o problema era o ponto de acesso desligado, o nó volta sozinho.
* O motivo do provisionamento fica no `audit.log` (5003–5005).
