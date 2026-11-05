# ADR 0006 — Serviços tolerantes a falhas e configuração externa

## Decisão

O arranque não falha quando o microSD, Wi‑Fi, MQTT ou BLE não estão
disponíveis. O sensor continua a adquirir dados através do Message Buffer.
Cada consumidor recebe uma fila própria através do dispatcher, pelo que uma
falha ou fila cheia não bloqueia os restantes consumidores.

As definições operacionais são lidas de `/sdcard/econode.json`; na ausência
do ficheiro são usados valores seguros. Credenciais nunca são escritas no
log. O armazenamento serializa o acesso ao cartão com mutex.

## Consequências

O equipamento pode operar offline e sincronizar/publicar quando o transporte
voltar. O NimBLE expõe o Environmental Sensing Service e um serviço
proprietário de configuração; as características de SSID e palavra-passe são
write-only. A configuração BLE deve ser usada com o emparelhamento seguro
ativado no produto final e nunca transmite a palavra-passe em logs ou
telemetria.
