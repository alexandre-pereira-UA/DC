# ADR 0002: Partilha do Barramento SPI entre TFT e Cartão MicroSD

* **Data:** 2026-10-27
* **Estado:** Aceite

## Contexto
O microcontrolador ESP32-C6 partilha o periférico SPI2_HOST entre o ecrã TFT ST7735 e o leitor de cartões microSD. Ambos os periféricos exigem acessos concorrentes sem corrupção de tráfego.

## Decisão
Implementar partilha direta do barramento SPI protegida por um Mutex (`spi_bus_mutex`) e linhas de *Chip Select* (CS) independentes, serializando o arranque de ambos os periféricos.

## Alternativas Consideradas
* **Tarefa Árbitro dedicada:** Criar uma tarefa única gestora de SPI. Rejeitada por introduzir sobrecarga desnecessária de filas e latência para periféricos que não competem com frequência crítica no arranque.

## Consequências
* Antes de qualquer transmissão SPI (atualização do framebuffer do ecrã ou escrita de bloco FATFS no SD), a tarefa respetiva tem de adquirir o mutex com timeout definido, libertando-o no final.