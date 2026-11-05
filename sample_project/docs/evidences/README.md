# Evidências de validação

Uma subpasta por requisito (`RF1/`, `RF3/`, ...). Um requisito só passa a **validado** quando existir aqui a evidência referida na tabela do README.

## Tipos de evidência
* Fotografia da montagem ou do ecrã (`.jpg`).
* Vídeo curto do comportamento (`.mp4`).
* Excerto de log do monitor série (`.txt`), com a data e o *commit* testado.
* Excerto de ficheiro gerado (`readings.csv`, `audit.log`).

## Modelo de teste (copiar por teste)
| Campo | Valor |
|---|---|
| Teste | (ex.: remover o cabo I2C com o sistema a funcionar) |
| Requisitos | RF1, RF3, RNF2 |
| Commit / data | |
| Procedimento | |
| Resultado esperado | (ex.: LED vermelho, aviso no terminal, aquisição retoma ao religar) |
| Resultado obtido | |
| Ficheiro | `RF1/i2c-removido.mp4` |

## Testes previstos (a completar)
* Arrancar sem o DHT20 ligado e ligá-lo depois.
* Remover o cabo I2C em funcionamento e voltar a ligá-lo.
* Arrancar sem cartão e remover o cartão em funcionamento.
* LED: auto-teste do arranque (verde, amarelo, azul, vermelho) e botão BOOT.
* Brilho: rodar o potenciómetro de um extremo ao outro.
