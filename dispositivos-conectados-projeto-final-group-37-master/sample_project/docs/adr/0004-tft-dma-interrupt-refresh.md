# ADR 0004: Atualização do Ecrã TFT via DMA e Interrupções no Barramento SPI

* **Data:** 2026-10-29
* **Estado:** Aceite
* **Requisitos associados:** RF2, RF11, RNF1

## Contexto
O ecrã TFT ST7735 possui uma resolução de 160x80 píxeis em formato de cor RGB565 (16 bits por pixel), totalizando 25.600 bytes por atualização completa do *framebuffer*. A uma frequência de relógio de 8 MHz no barramento SPI2_HOST, o envio deste bloco de dados demora aproximadamente 25 a 26 milissegundos.

A utilização da primitiva `spi_device_polling_transmit()` força o núcleo do processador a permanecer em espera ativa (*busy-wait*) durante todo o período de transmissão, desperdiçando ciclos de clock e impedindo a execução de outras tarefas FreeRTOS de igual ou menor prioridade.

## Decisão
Adotar a transmissão por DMA orientada a interrupções através da função `spi_device_transmit()`, com o canal configurado como `SPI_DMA_CH_AUTO`.

Durante a transferência dos 25,6 KB de píxeis pelo controlador de hardware do periférico SPI, a tarefa que comanda o ecrã transita automaticamente para o estado bloqueado (*blocked*), libertando o CPU para processar outras tarefas do sistema (como a aquisição do sensor ou comunicação) ou para entrar no estado *idle* e poupar energia.

## Alternativas Consideradas
* **Espera Ativa (`spi_device_polling_transmit`):** Simples de implementar, mas bloqueia o CPU durante ~25 ms por frame, violando o princípio de não bloqueio entre tarefas (RNF1) e a estratégia de eficiência energética (RF11).
* **Atualização Parcial por "Dirty Rectangles":** Atualizar apenas os retângulos de píxeis que sofrem alteração. Rejeitada para a fase inicial devido à complexidade acrescida de gestão de áreas na memória, mantendo-se como hipótese de otimização futura.

## Consequências
* **Positivas:** Liberta o CPU durante as transmissões gráficas, reduz a latência de agendamento de outras tarefas e diminui o consumo energético médio do microcontrolador (RF11).
* **Negativas / Cuidados:** O *framebuffer* tem de estar alocado em memória interna compatível com DMA e alinhado a 32 bits, não podendo ser modificado durante uma transação em curso.

## Atualização 2026-11-26: envio só das faixas que mudam (guião do TFT, Q4)
O guião do TFT pede que se redesenhem apenas as zonas que mudam. Com o *framebuffer* completo, o ecrã já não piscava, mas cada amostra enviava os 25,6 KB, mesmo quando só mudava a temperatura.

**Decisão:** a alternativa "atualização parcial", rejeitada na fase inicial, é adotada numa forma simples: por **faixas de linhas com a largura toda**. Numa imagem de 160 píxeis de largura, as linhas `y0..y1` ocupam memória contínua no *framebuffer*, por isso cada faixa continua a ser **uma só transação DMA** com `spi_device_transmit()`, sem cópias para outro buffer (`lcd_flush_rows()` em `display.c`). Não é preciso gerir retângulos arbitrários, que era a complexidade que tinha levado à rejeição.
* Cada valor (temperatura, humidade) tem a sua faixa de 16 linhas e só é redesenhado e enviado se o texto mudou; o texto anterior é apagado pintando a faixa com a cor de fundo.
* A barra de estado envia só as suas 15 linhas quando o `system_status` muda.
* O ecrã inteiro só é enviado no arranque.

**Consequências:** cada atualização de um valor passa de 25,6 KB (~26 ms) para ~5 KB (~5 ms) no barramento SPI. O mutex do SPI fica preso menos tempo, o que reduz a espera do cartão microSD (ADR 0002), e há menos consumo (RF11/RNF8). O desenho do ecrã não muda. Mantém-se o cuidado de não alterar o *framebuffer* durante uma transação.

## Atualização 2026-12-06: reenvio periódico da configuração e do ecrã

### Contexto
O ST7735 perde a configuração quando fica sem alimentação: ao ser retirado e recolocado, ou numa quebra de tensão durante uma transmissão Wi-Fi. Volta em *sleep* e com os registos por omissão, e a luz de fundo (PWM) continua acesa, por isso o ecrã fica iluminado mas sem imagem. A ligação SPI ao TFT é só de escrita: o nó não consegue saber se o ecrã está presente.

### Decisão
* `lcd_refresh()` a cada 10 s (`LCD_REFRESH_MS`): `SLPOUT` (a espera de 120 ms é feita sem o mutex do SPI), `COLMOD`, `MADCTL`, `INVON`, `DISPON` e o *framebuffer* completo, que tem sempre o ecrã atual.
* Sem reset por hardware nem `SWRESET`, que apagariam o ecrã e o fariam piscar a cada 10 s.

### Consequências
* O ecrã inteiro deixa de ser enviado só no arranque: 25,6 KB (~26 ms de SPI) a cada 10 s, além das faixas que mudam.
* Um TFT recolocado volta em ≤ 10 s. Num ecrã a funcionar o reenvio não se nota, porque os registos e os píxeis são iguais.
* As medições do RNF8 (ADR 0019) são anteriores a esta alteração.