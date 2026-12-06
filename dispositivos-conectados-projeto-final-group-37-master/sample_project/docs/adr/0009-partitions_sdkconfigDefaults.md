# ADR 0009: Tabela de partições própria e política de configuração do build

* **Data:** 2026-11-15
* **Estado:** Aceite

## Contexto
Com a integração conjunta de BLE (NimBLE), Wi-Fi, cliente MQTT, TLS e cJSON, a imagem compilada da aplicação (`sample_project.bin`) atingiu cerca de **1.584 KB (~1,55 MiB / `0x18be70`)**, com **1.463.188 B** de Flash Code e **212.693 B** (47,04%) de DIRAM segundo o `idf.py size`.

Tanto a tabela de partições por omissão (1 MB) como o *preset* "Single factory app (large)" (~1,5 MB / `0x177000`) revelaram-se insuficientes, provocando falha de compilação (`overflow 0x14e70` de ~83,6 KB no *preset* large). Para poder correr em qualquer máquina.

## Decisão
1. **Tabela personalizada (`partitions.csv`):** Definir uma partição `factory` de **3 MB (`0x300000`)** assumindo Flash de **4 MB**, garantindo compatibilidade com todas as variantes comerciais do módulo ESP32-C6-WROOM-1 (4 MB ou 8 MB).
2. **`sdkconfig.defaults`:** Versionar apenas as opções que diferem do padrão do ESP-IDF (alvo `esp32c6`, suporte a nomes longos no FatFs `CONFIG_FATFS_LFN_HEAP=y` necessário para ficheiros `.json`, NimBLE apenas em modo periférico com 1 ligação máxima, Flash de 4 MB e tabela personalizada). O ficheiro `sdkconfig` completo gerado localmente não é fonte de verdade.

## Alternativas consideradas
* **Tabela por omissão (1 MB):** Rejeitada; a aplicação excede o limite em mais de 500 KB.
* **Preset "Single factory app (large)" (~1,5 MB / `0x177000`):** Testada e rejeitada; o binário atual já excede este limite em 85.616 bytes (~83,6 KB).
* **Tabela com OTA (duas partições de aplicação):** Desnecessária face aos requisitos do projeto e consumiria o dobro da Flash; fica apenas como possível evolução futura.
* **Versionar o `sdkconfig` completo no Git:** Rejeitado por gerar centenas de linhas de ruído nos commits e conflitos entre versões menores do ESP-IDF.
* **Configuração manual via `menuconfig`:** Violaria diretamente o requisito de compilação automática sem passos manuais noutra máquina.

## Consequências
* **Folga atual (medida em 2026-11-15):** A partição `factory` de 3 MB (`3.145.728` B) oferece uma folga de **~1.488 KB (~1,45 MiB, ~48% livre)** face ao binário atual (~1,55 MiB), permitindo implementar os serviços RF9, RF10 e eventuais opções TLS sem novos ajustes de partição.
* **Memória RAM:** A utilização de DIRAM mantém-se saudável em **47,04%** (~234 KB livres).
* **Manutenção:** É obrigatório repetir o `idf.py size` sempre que forem ativadas novas pilhas ou bibliotecas pesadas (ex.: `mqtts://`/`wss://`) e validar periodicamente num *clone* limpo se o `sdkconfig.defaults` gera um build funcional sem intervenção manual.

## Atualização 2026-12-06: tamanho na v2.0
* Com a libcoap (cliente e servidor), o DTLS-PSK do MbedTLS, a persistência de *bonds* do NimBLE e a gestão de energia, `idf.py size` dá **1.842.783 B (~1,76 MiB)** de imagem: folga de **~1.272 KB (41,4 %)** na partição `factory` de 3 MB. A DIRAM está a **53,66 %** (242.593 de 452.112 B, ~205 KB livres).
* O `sdkconfig.defaults` ganhou: `CONFIG_COAP_CLIENT_SUPPORT`, `CONFIG_COAP_SERVER_SUPPORT`, `CONFIG_BT_NIMBLE_NVS_PERSIST`, Secure Connections só (`SM_SC_ONLY`), e as opções de energia do ADR 0019. Para terem efeito, é preciso apagar o `sdkconfig` local.