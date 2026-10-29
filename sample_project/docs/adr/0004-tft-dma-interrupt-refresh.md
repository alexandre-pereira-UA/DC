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