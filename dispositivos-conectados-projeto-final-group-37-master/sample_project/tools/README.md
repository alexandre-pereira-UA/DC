# Ferramentas de teste — servidores de telemetria

Servidores para testar o EcoNode no portátil, com o nó e o portátil **no mesmo hotspot (2,4 GHz)**.

| Protocolo | URI no nó (`telemetry_uri`) | Servidor | Porta |
|---|---|---|---|
| MQTT | `mqtt://<IP do portátil>:1883` | Mosquitto (`start_broker.ps1`) | TCP 1883 |
| MQTT sobre WebSocket | `ws://<IP do portátil>:9001` | Mosquitto (`start_broker.ps1`) | TCP 9001 |
| CoAP | `coap://<IP do portátil>` | `coap_server.py` | UDP 5683 |
| CoAPS (DTLS-PSK) | `coaps://<IP do portátil>` | `coap_server.py --key <PSK>` | UDP 5684 |

O URI pode ser alterado no `config.json`, por BLE (característica `E0C0DE04`, `1:<URI>`   e depois `1:1` na `E0C0DE05`). 
O servidor novo tem de estar a correr **antes** da troca com o hotspot em rede privada:
a nova configuração de rede tem 60 s para chegar ao servidor, senão é revertida (RF7').

---

## 1. Antes de começar

**IP do portátil:** `ipconfig` → "Endereço IPv4" do adaptador ligado ao hotspot (por exemplo `10.136.120.10`).
O `start_broker.ps1` também mostra os IPs ao arrancar.

**Rede privada:** a rede do hotspot deve estar como **Privada** no Windows (Definições → Rede e Internet →
Wi-Fi → propriedades da rede). Se o Windows não guardar a escolha, num PowerShell como administrador:
```powershell
Set-NetConnectionProfile -InterfaceAlias "Wi-Fi" -NetworkCategory Private
```

---

## 2. MQTT e WebSocket (Mosquitto)

**Requisito:** Mosquitto instalado (`C:\Program Files\mosquitto\mosquitto.exe`), ou o `mosquitto.exe`
nesta pasta ou no Ambiente de Trabalho.

Num PowerShell **como administrador**, nesta pasta:
```powershell
.\start_broker.ps1
```
O script:
* para o serviço Mosquitto do Windows, se estiver a correr (para libertar a porta 1883);
* cria a regra de firewall `Mosquitto EcoNode` (TCP 1883 e 9001), se ainda não existir;
* mostra os IPs do portátil;
* arranca o Mosquitto com o `local.conf` em modo detalhado (`-v`), onde se veem os `PUBLISH` e `PUBACK`.

O `local.conf` aceita ligações de qualquer dispositivo da rede, sem autenticação:
```
allow_anonymous true
listener 1883 0.0.0.0
protocol mqtt
listener 9001
protocol websockets
```

Se o PowerShell bloquear o script: `Set-ExecutionPolicy -Scope Process Bypass` e voltar a correr.

**Ver as mensagens no MQTTX:** ligar a `mqtt://<IP do portátil>:1883` e subscrever `econode/1036/#`
(leituras em `econode/1036/data`, eco da configuração em `econode/1036/config/state`).
Para alterar a configuração por MQTT: publicar o JSON em `econode/1036/config/set` com QoS 1.

---

## 3. CoAP

**Requisito:** Python 3 (só biblioteca padrão).

Regras de firewall, uma vez só, num PowerShell como administrador:
```powershell
New-NetFirewallRule -DisplayName "EcoNode CoAP 5683"  -Direction Inbound -Protocol UDP -LocalPort 5683 -Action Allow -Profile Private
New-NetFirewallRule -DisplayName "EcoNode CoAPS 5684" -Direction Inbound -Protocol UDP -LocalPort 5684 -Action Allow -Profile Private
```

Arrancar, nesta pasta:
```powershell
python coap_server.py
```
O servidor responde a cada POST confirmável (CON) em `/econode/1036/data` e `/econode/1036/config/state`
com um ACK 2.04; responde ao ping CoAP (CON vazio) com RST, que é o que o nó usa para saber que o
servidor está disponível. Reenvios do mesmo pedido (ACK perdido) recebem o mesmo ACK e são assinalados
como duplicados, sem contar duas vezes.

---

## 4. CoAPS (DTLS-PSK)

**Requisito:** `python-mbedtls`, que no Windows só tem pacotes para o **Python 3.11 ou 3.12**:
```powershell
py -3.12 -m pip install python-mbedtls
```

No `config.json` do nó:
```json
"telemetry_uri": "coaps://<IP do portátil>",
"coap_psk_identity": "econode-1036",
"coap_psk_key": "<PSK>"
```

Arrancar, nesta pasta, com a **mesma PSK**:
```powershell
py -3.12 coap_server.py --key <PSK>
```
Abre o CoAP (5683) e o CoAPS (5684) ao mesmo tempo. Outras opções:
```powershell
py -3.12 coap_server.py --key <PSK> --identity econode-1036 --port 5683 --sport 5684
```

---

## 5. Cliente CoAP (RF14)

Com o nó em `coap://` ou `coaps://`, o nó também é servidor CoAP:
```powershell
python coap_client.py observe coap://<IP da placa>/econode/1036/data
python coap_client.py get     coap://<IP da placa>/econode/1036/config
python coap_client.py put     coap://<IP da placa>/econode/1036/config '{\"sampling_period\":60}'
py -3.12 coap_client.py observe coaps://<IP da placa>/econode/1036/data --key <PSK>
```
O IP da placa aparece no monitor (`IPv4 acquired: …`). No PowerShell, as aspas dentro do JSON
escrevem-se `\"`. Ctrl+C no `observe` cancela a subscrição.

---

## 6. Problemas comuns

| Sintoma | Causa provável | Solução |
|---|---|---|
| `WinError 10048` ao arrancar o servidor CoAP | Outra instância a usar a porta | Fechar o outro terminal, ou `Get-NetUDPEndpoint -LocalPort 5683` para ver o processo |
| O nó não liga ao servidor (`No answer to CoAP ping`, `not confirmed`) | Firewall ou rede pública | Confirmar as regras e a rede como **Privada** |
| O nó volta ao URI anterior ao fim de 60 s (`Config changed by rollback`) | O servidor novo não estava a correr | Arrancar o servidor antes de trocar o URI |
| CoAPS: `DTLS handshake timed out` | PSK ou identidade diferentes, ou servidor sem `--key` | Usar a mesma PSK e identidade no nó e no servidor |
| `start_broker.ps1` não encontra o Mosquitto | `mosquitto.exe` noutro sítio | Pôr o script na pasta do Mosquitto ou instalar no caminho por omissão |

---

## 7. No fim dos testes

Remover as regras de firewall:
```powershell
Remove-NetFirewallRule -DisplayName "EcoNode CoAP 5683","EcoNode CoAPS 5684","Mosquitto EcoNode"
```