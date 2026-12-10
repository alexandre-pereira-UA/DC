# Evidências — RF6 (brilho do ecrã pelo potenciómetro)

> Esta pasta também evidencia o **RNF4** (controlo simples do brilho, sem menus).

O potenciómetro (GPIO0, ADC1) é lido a cada 500 ms pela tarefa do `backlight`, com média exponencial,
estabilização contra pequenas variações e uma zona morta de 100 mV em cada extremo; o valor controla
o PWM da luz de fundo (LEDC, 12 bits, máximo 95 %) (ADR 0010). Sem interação, o ecrã
escurece para o mínimo e volta ao brilho do potenciómetro ao detetar atividade (ADR 0019).

## Ficheiros
| Ficheiro | O que mostra |
|---|---|
| [`Max-Min-Terminal.mp4`](Max-Min-Terminal.mp4) | Potenciómetro rodado do mínimo ao máximo: o brilho do ecrã acompanha e o monitor mostra `Pot … mV -> duty …/4095` |
| [`backlight-testing.mp4`](backlight-testing.mp4) | Teste da luminosidade do TFT: ao rodar o potenciómetro, o brilho do ecrã varia entre os níveis mínimo e máximo. |

## Teste — Rodar o potenciómetro
| Campo | Valor |
|---|---|
| Procedimento | 1. Com o nó a funcionar e o monitor aberto, rodar o potenciómetro até ao mínimo.<br>2. Rodar até ao máximo.<br>3. Rodar devagar a meio do curso. |
| Resultado | O brilho acompanha o potenciómetro; nos extremos fica estável no mínimo e no máximo (zona morta). Pequenas variações de leitura não fazem o brilho mudar constantemente. |

## Observações
* **Remoção do potenciómetro:** com uma resistência de 100 kΩ entre o GPIO0 e o GND, um potenciómetro retirado lê ~0 V. Se a leitura ficar a ~0 V durante 3 leituras seguidas (~1,5 s), vindo de um valor acima de 100 mV, o nó mantém o último brilho (`Potentiometer removed: keeping duty …`); quando volta, `Potentiometer back`. Uma falha momentânea de contacto do cursor (1 leitura) é ignorada.
* **Brilho mínimo sem interação:** com `sampling_period` ≥ 45 s, o ecrã escurece 5 s depois da última atividade (ver `RF11-RNF8/Backlight-Dim.png`).
