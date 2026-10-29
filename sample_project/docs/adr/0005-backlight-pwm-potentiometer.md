# ADR 0005: Controlo de Retroiluminação por Hardware PWM (LEDC) e Leitura de Potenciómetro no ADC1

* **Data:** 2026-10-29
* **Estado:** Aceite
* **Requisitos associados:** RF6, RF11, RNF1, RNF7

## Contexto
O requisito RF6 exige o controlo ajustável do brilho do ecrã TFT através de um potenciómetro analógico, contribuindo para a interface com o utilizador e a otimização do consumo de bateria (RF11). 

Era necessário definir a arquitetura de amostragem do sinal analógico e a modulação da linha de retroiluminação (`PIN_LIT`), garantindo que o ajuste é feito de forma suave, sem interferir com a cadência da tarefa de aquisição e evitando a desativação acidental total do ecrã.

## Decisão
1. **Geração de Sinal de Brilho:** Utilizar o periférico dedicado de hardware **LEDC** (PWM) no pino GPIO 10, com resolução de 10 bits (duty cycle de 0 a 1023) e frequência de 5 kHz (inaudível e isenta de cintilação visível).
2. **Leitura Analógica:** Utilizar o driver `esp_adc/adc_oneshot.h` no canal ADC1_CH0 (GPIO 0), configurado com atenuação de 12 dB para cobrir a gama de tensão total de 0 a 3,3 V.
3. **Execução Assíncrona e Desacoplada:** Isolar a leitura e o ajuste numa tarefa dedicada (`backlight_task` / `pot_task`) com período de amostragem de 100 ms, sem qualquer dependência direta do módulo de visualização ou da tarefa do sensor (RNF7).
4. **Limiar Mínimo de Segurança:** Impor por software um valor mínimo de *duty cycle* de ~6% (valor 60/1023), impedindo que o ecrã se apague na totalidade quando o potenciómetro é rodado até ao fim do curso, evitando que o utilizador confunda brilho nulo com avaria do equipamento.
5. **Soft-Start no Arranque:** Manter o sinal PWM a 0 durante a sequência de inicialização de hardware do ecrã e ligá-lo apenas após o desenho do primeiro quadro, eliminando o efeito de piscar no arranque.

## Alternativas Consideradas
* **ADC em Modo Contínuo com DMA:** Sobredimensionado para ler uma entrada humana lenta (potenciómetro), introduzindo complexidade desnecessária de buffers circulares.
* **Leitura do Potenciómetro dentro da Tarefa do Sensor:** Rejeitada por acoplar indevidamente duas funções não relacionadas (leitura ambiental periódica vs. interface de utilizador).

## Consequências
* **Positivas:** Zero consumo de CPU para manter o nível de iluminação ativo (o gerador LEDC opera autonomamente por hardware). Ajuste contínuo e responsivo (10 Hz).
* **Positivas:** Permite que no futuro o módulo `power_mgr` (RF11) consiga reduzir o brilho programaticamente em modos de poupança sem colidir com o potenciómetro.