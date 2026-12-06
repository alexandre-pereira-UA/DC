# ADR 0010: Componente `backlight` com ADC calibrado e PWM (RF6)

* **Data:** 2026-11-20
* **Estado:** Aceite
* **Requisitos associados:** RF6, RNF1, RNF5, RNF7

## Contexto
O RF6 estava implementado dentro de `components/display/display.c`: uma tarefa `pot_task` (prioridade 4) lia o valor bruto do ADC a cada 100 ms e escrevia sempre o duty do PWM, sem calibração e com valores fixos no código (duty mínimo 60/1023). Isto misturava no módulo do ecrã uma responsabilidade que não é dele, contrariava o diagrama de arquitetura (que prevê `backlight.h/.c`), não seguia o guião P1 (calibração do ADC, Questões 12 e 13) e exigia recompilar para ajustar o comportamento (RNF5).

## Decisão
Criar o componente `components/backlight/` (`backlight.h` / `backlight.c`) com a tarefa `backlight_task` (prioridade 2):
1. **ADC oneshot** (guião P1, secção 4.5): unidade e canal obtidos a partir do GPIO com `adc_oneshot_io_to_channel()`, atenuação de 12 dB, 12 bits, média de 4 leituras por ciclo.
2. **Calibração:** esquema *curve fitting* do ESP-IDF (`adc_cali_create_scheme_curve_fitting`); se não estiver disponível, calibração linear básica com o fundo de escala configurado.
3. **PWM:** LEDC a 5 kHz com 13 bits (guião P1, secção 4.4) no pino LIT do TFT.
4. **Histerese:** o duty só é atualizado quando a tensão do potenciómetro varia pelo menos `hysteresis_mv`.
5. **Parâmetros no `config.json`** (objeto `backlight`: `period_ms`, `min_duty_pct`, `hysteresis_mv`, `pot_full_scale_mv`, `screen_timeout_s`), validados por intervalo e lidos em cada ciclo com `config_get_backlight()`, sem cópias locais. `screen_timeout_s` é opcional e assume 0 (desativado) para preservar o comportamento existente.

A leitura continua periódica porque o ADC em modo oneshot não gera interrupção quando o valor muda; o período é configurável.

## Alternativas consideradas
* **Manter o código em `display.c`:** rejeitada por coesão e pelo RNF7.
* **ADC em modo contínuo (DMA):** desnecessário para um botão rodado à mão e com mais consumo.
* **Valor bruto sem calibração:** rejeitada; o guião mostra a diferença entre a tensão real e a lida (Questão 11).

## Consequências
* O `display` deixa de depender de `esp_adc` e `esp_driver_ledc`.
* O `backlight` é inicializado em `app_main` depois de `config_init()` e antes do ecrã de arranque.
* Com `LEDC_AUTO_CLK`, o PWM para durante o light sleep. A fonte de relógio (`LEDC_USE_RC_FAST_CLK`) será revista na estratégia de consumo (RF11 / RNF8).


## Atualização 2026-12-06: estado atual do `backlight`
* **PWM:** LEDC a 5 kHz com **12 bits** (não 13), relógio XTAL e `LEDC_SLEEP_MODE_KEEP_ALIVE` (ADR 0019). O duty máximo fica em 95 % (`BACKLIGHT_DUTY_TOP`).
* **Leitura:** a cada 500 ms (`period_ms`), com média exponencial (3/4 do valor anterior) e zona morta de 100 mV em cada extremo do potenciómetro.
* **Brilho mínimo sem interação e botão BOOT:** ver ADR 0019, ponto 4. O `screen_timeout_s` continua a ser aceite no `config.json`, mas não tem efeito.
* **Remoção do potenciómetro:**
  * *pull-down* externo de 100 kΩ entre o GPIO0 e o GND. O *pull-down* interno (`gpio_pulldown_en()` + `gpio_sleep_sel_dis()`) não fixou o pino a 0 V nesta montagem: sem potenciómetro, o pino flutuava e as leituras pareciam rotações;
  * um salto de mais de 100 mV para menos de 30 mV numa só leitura é tratado como remoção: mantém-se o último brilho, também ao sair do brilho mínimo. Volta a seguir o potenciómetro quando a leitura passa os 100 mV (a zona morta), para o ruído do contacto a entrar não ser tomado como regresso;
  * limitação: uma rotação até ao mínimo em menos de 500 ms não se distingue de uma remoção. Basta mexer no potenciómetro para voltar ao normal.