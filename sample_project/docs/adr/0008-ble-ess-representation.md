# ADR 0008: Representação de Dados no Environmental Sensing Service (ESS) e Valores Desconhecidos

* **Data:** 2026-11-11
* **Estado:** Aceite
* **Requisitos associados:** RF8, RNF6

## Contexto
O requisito RF8 exige a exposição de temperatura e humidade através do serviço padrão Bluetooth SIG Environmental Sensing Service (UUID 0x181A) com as características Temperature (0x2A6E) e Humidity (0x2A6F) em modo leitura e notificação. A especificação do projeto exige ainda campos de versão de formato e tratamento de amostras com erro.

## Decisão
1. **Conformidade Bluetooth SIG:**
   * **Temperature (0x2A6E):** Inteiro de 16 bits com sinal (`int16_t`), resolução de 0,01 °C, little-endian. Valor reservado de erro: `0x8000` (-327,68 °C).
   * **Humidity (0x2A6F):** Inteiro de 16 bits sem sinal (`uint16_t`), resolução de 0,01 %, little-endian. Valor reservado de erro: `0xFFFF` (655,35 %).
2. **Tratamento de Amostras Inválidas:**
   * Quando uma amostra chega sem a flag `SAMPLE_FLAG_VALID`, o módulo BLE publica imediatamente os valores reservados `0x8000` e `0xFFFF`.
3. **Ausência de campo `format_version` no ESS:**
   * Ao contrário do serviço proprietário (RF9) onde o guião exige explicitamente `format_version`, as características do ESS seguem estritamente a norma pública do Bluetooth SIG para garantir interoperabilidade direta com qualquer aplicação genérica (nRF Connect, LightBlue).