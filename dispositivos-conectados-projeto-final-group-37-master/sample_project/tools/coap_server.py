"""
Servidor de teste CoAP para o EcoNode.

  coap://   UDP 5683, standard library only
  coaps://  UDP 5684, DTLS 1.2 with a pre-shared key (needs: pip install python-mbedtls,
            which has Windows wheels only for Python 3.11 and 3.12)

Responde aos pedidos POST confirmáveis em /econode/1036/data e /econode/1036/config/state com
ACK 2.04 Changed. Assim, a placa marca o registo como enviado e avança a posição no cartão SD.
Se a placa repetir um pedido porque perdeu o ACK, o servidor envia a mesma resposta sem contar
o registo outra vez.

    python coap_server.py                                   coap:// only
    python coap_server.py --key <PSK>                       coap:// and coaps://
    python coap_server.py --key <PSK> --identity econode-1036 --port 5683 --sport 5684

Exemplo de definições da placa em config.json:
    "telemetry_uri": "coap://<IP do portátil>"   or   "coaps://<IP do portátil>"
    "coap_psk_identity": "econode-1036",  "coap_psk_key": "<same PSK as --key>"
Regra de firewall do Windows (PowerShell como administrador):
    New-NetFirewallRule -DisplayName "EcoNode CoAP 5683"  -Direction Inbound -Protocol UDP -LocalPort 5683 -Action Allow -Profile Private
    New-NetFirewallRule -DisplayName "EcoNode CoAPS 5684" -Direction Inbound -Protocol UDP -LocalPort 5684 -Action Allow -Profile Private
Remova as regras no fim dos testes:
    Remove-NetFirewallRule -DisplayName "EcoNode CoAP 5683","EcoNode CoAPS 5684"
"""
import argparse
import json
import socket
import threading
import time
from collections import OrderedDict

CON, NON, ACK, RST = 0, 1, 2, 3
POST = 0x02
CHANGED = 0x44          # Resposta 2.04.
BAD_REQUEST = 0x80      # Resposta 4.00.
NOT_FOUND = 0x84        # Resposta 4.04.
URI_PATH = 11
NODE = "1036"
DATA_PATH = ["econode", NODE, "data"]
STATE_PATH = ["econode", NODE, "config", "state"]


def parse(datagram):
    """Lê uma mensagem e devolve os seus campos, ou None se estiver mal formada."""
    try:
        if len(datagram) < 4 or datagram[0] >> 6 != 1:
            return None
        mtype = (datagram[0] >> 4) & 0x3
        tkl = datagram[0] & 0x0F
        code = datagram[1]
        mid = int.from_bytes(datagram[2:4], "big")
        pos = 4 + tkl
        token = datagram[4:pos]
        path, number = [], 0
        while pos < len(datagram) and datagram[pos] != 0xFF:
            delta, length = datagram[pos] >> 4, datagram[pos] & 0x0F
            pos += 1
            if delta == 13:
                delta = datagram[pos] + 13; pos += 1
            elif delta == 14:
                delta = int.from_bytes(datagram[pos:pos + 2], "big") + 269; pos += 2
            if length == 13:
                length = datagram[pos] + 13; pos += 1
            elif length == 14:
                length = int.from_bytes(datagram[pos:pos + 2], "big") + 269; pos += 2
            number += delta
            value = datagram[pos:pos + length]
            pos += length
            if number == URI_PATH:
                path.append(value.decode("utf-8", errors="replace"))
        payload = datagram[pos + 1:] if pos < len(datagram) else b""
        return mtype, code, mid, token, path, payload
    except IndexError:
        return None


def ack(mid, token, code):
    """Monta uma resposta ACK."""
    return bytes([0x40 | (ACK << 4) | len(token), code]) + mid.to_bytes(2, "big") + token

def rst(mid):
    """Monta uma resposta RST."""
    return bytes([0x40 | (RST << 4), 0]) + mid.to_bytes(2, "big")

class Handler:

    def __init__(self, tag):
        """Prepara o estado usado para tratar os pedidos."""
        self.tag = tag
        self.recent = OrderedDict()     
        self.last_seq = None
        self.lock = threading.Lock()

    def process(self, datagram, addr):
        """Trata um pedido e devolve a resposta, se for preciso."""
        msg = parse(datagram)
        if msg is None:
            return None
        mtype, code, mid, token, path, payload = msg
        with self.lock:
            if mtype == CON and (addr, mid) in self.recent:
                print(f"{self.tag}   duplicate CON mid={mid} from {addr[0]}: ACK sent again")
                return self.recent[(addr, mid)]

            now = time.strftime('%H:%M:%S')
            if code == 0:                       # Trata um ping CoAP.
                if mtype == CON:
                    print(f"{now} {self.tag} ping from {addr[0]} -> RST")
                    return rst(mid)
                return None
            if code == POST and path == STATE_PATH:
                print(f"{now} {self.tag} config echo: {payload.decode('utf-8', 'replace')}")
                reply = ack(mid, token, CHANGED)
            elif code != POST or path != DATA_PATH:
                print(f"{now} {self.tag} code 0x{code:02x} on /{'/'.join(path)} -> 4.04")
                reply = ack(mid, token, NOT_FOUND)
            else:
                try:
                    data = json.loads(payload.decode("utf-8"))
                    seq = data.get("seq")
                    note = ""
                    if self.last_seq is not None and isinstance(seq, int):
                        if seq <= self.last_seq:
                            note = "  (resent after a lost ACK or a reconnection)"
                        elif seq != self.last_seq + 1:
                            note = f"  (jump from {self.last_seq})"
                    if isinstance(seq, int) and (self.last_seq is None or seq > self.last_seq):
                        self.last_seq = seq
                    print(f"{now} {self.tag} mid={mid} token={token.hex()} seq={seq} "
                          f"pending={data.get('pending')} T={data.get('temp_c')} H={data.get('hum_pct')} "
                          f"utc={data.get('utc')}{note}")
                    reply = ack(mid, token, CHANGED)
                except (UnicodeDecodeError, json.JSONDecodeError):
                    reply = ack(mid, token, BAD_REQUEST)

            if mtype != CON:
                return None
            self.recent[(addr, mid)] = reply
            if len(self.recent) > 256:
                self.recent.popitem(last=False)
            return reply


def serve_coap(port):
    """Abre o servidor CoAP e responde aos pedidos recebidos."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("0.0.0.0", port))
    sock.settimeout(1.0)        
    handler = Handler("[coap ]")
    print(f"coap://  on udp/{port}")
    while True:
        try:
            datagram, addr = sock.recvfrom(2048)
        except socket.timeout:
            continue
        except ConnectionResetError:    
            continue
        reply = handler.process(datagram, addr)
        if reply:
            sock.sendto(reply, addr)


# ----------------------------------------- coaps:// --------------------------------------------

def serve_coaps(port, identity, key):
    """Abre o servidor CoAPS e mantém uma sessão DTLS por cliente no mesmo socket UDP.

    Usar um socket por cliente não funciona bem no Windows, porque os datagramas podem
    chegar ao socket errado.
    """
    try:
        from mbedtls import tls
        from mbedtls.exceptions import TLSError
    except ImportError:
        print("coaps:// disabled: run 'pip install python-mbedtls' (Python 3.11 or 3.12)")
        return

    ctx = tls.ServerContext(tls.DTLSConfiguration(
        pre_shared_key_store={identity: key.encode()},
        validate_certificates=False,
    ))
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("0.0.0.0", port))
    sock.settimeout(1.0)
    handler = Handler("[coaps]")
    sessions = {}                    
    print(f"coaps:// on udp/{port} (DTLS-PSK, identity '{identity}')")

    def new_session(addr):
        """Cria uma sessão DTLS para o cliente."""
        buf = ctx.wrap_buffers()
        buf.setcookieparam(f"{addr[0]}:{addr[1]}".encode()) 
        return {"buf": buf, "up": False, "seen": time.time()}

    def flush(buf, addr):
        """Envia os dados DTLS que estão prontos."""
        while True:
            out = buf.peek_outgoing(4096)
            if not out:
                return
            sock.sendto(out, addr)
            buf.consume_outgoing(len(out))

    def log(addr, text):
        """Mostra uma mensagem com o endereço do cliente."""
        print(f"{time.strftime('%H:%M:%S')} [coaps] {addr[0]}:{addr[1]} {text}")

    while True:
        try:
            datagram, addr = sock.recvfrom(4096)
        except socket.timeout:
            now = time.time()
            for a in [a for a, s in sessions.items() if now - s["seen"] > 600]:
                del sessions[a]      
            continue
        except ConnectionResetError: 
            continue

        s = sessions.get(addr)
        if s is None:
            s = sessions[addr] = new_session(addr)
        s["seen"] = time.time()
        buf = s["buf"]
        try:
            buf.receive_from_network(datagram)
            if not s["up"]:
                try:
                    while buf._handshake_state is not tls.HandshakeStep.HANDSHAKE_OVER:
                        try:
                            buf.do_handshake()       
                        except tls.WantWriteError:
                            flush(buf, addr)
                    s["up"] = True
                    log(addr, "DTLS session established")
                except tls.WantReadError:
                    pass                              
                except tls.HelloVerifyRequest:
                    flush(buf, addr)                  
                    sessions[addr] = new_session(addr)
                    continue
                flush(buf, addr)
                if not s["up"]:
                    continue
            while True:
                try:
                    data = buf.read(4096)
                except tls.WantReadError:
                    break
                if not data:
                    break                             
                reply = handler.process(data, addr)
                if reply:
                    buf.write(reply)
            flush(buf, addr)
        except TLSError:
            log(addr, "session closed" if s["up"] else "handshake failed - wrong PSK or identity?")
            try:
                flush(buf, addr)                     
            except Exception:
                pass
            sessions.pop(addr, None)


def main():
    """Lê as opções e inicia os servidores pedidos."""
    ap = argparse.ArgumentParser(description="EcoNode CoAP/CoAPS test server")
    ap.add_argument("--port", type=int, default=5683, help="coap:// port (default 5683)")
    ap.add_argument("--sport", type=int, default=5684, help="coaps:// port (default 5684)")
    ap.add_argument("--key", help="PSK, same as coap_psk_key; without it only coap:// starts")
    ap.add_argument("--identity", default="econode-1036", help="PSK identity (coap_psk_identity)")
    args = ap.parse_args()

    if args.key:
        threading.Thread(target=serve_coaps, args=(args.sport, args.identity, args.key), daemon=True).start()
    print("Ctrl+C to stop")
    serve_coap(args.port)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nCoAP server stopped")