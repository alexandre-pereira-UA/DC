"""
Cliente para testar o CoAP do EcoNode (dados em tempo real e configuração).

    python coap_client.py observe coap://<IP da placa>/econode/1036/data
    python coap_client.py get     coap://<IP da placa>/econode/1036/config
    python coap_client.py put     coap://<IP da placa>/econode/1036/config '{"sampling_period":5}'

Para usar coaps://, use a mesma PSK da placa. Requer python-mbedtls e Python 3.11 ou 3.12:
    py -3.12 coap_client.py observe coaps://<IP da placa>/econode/1036/data --key <PSK>

observe: envia GET com Observe=0 (RFC 7641) e mostra cada aviso recebido. Os avisos CON recebem
uma confirmação vazia (ACK), para manter a subscrição ativa na placa.
Ctrl+C cancela a subscrição (GET com Observe=1) e termina.
"""
import argparse
import os
import socket
import sys
import time
from urllib.parse import urlparse

CON, NON, ACK, RST = 0, 1, 2, 3
GET, POST, PUT = 1, 2, 3
OBSERVE, URI_PATH, CONTENT_FORMAT = 6, 11, 12
JSON_FORMAT = 50
ACK_TIMEOUT, MAX_RETRANSMIT = 2.0, 4


def encode_uint(v):
    """Converte um número para bytes."""
    out = b""
    while v:
        out = bytes([v & 0xFF]) + out
        v >>= 8
    return out


def encode_options(options):
    """Converte as opções CoAP para bytes."""
    out, last = b"", 0
    for number, value in sorted(options, key=lambda o: o[0]):
        def nibble(x):
            """Converte um valor para o formato usado nas opções CoAP."""
            if x < 13:
                return x, b""
            if x < 269:
                return 13, bytes([x - 13])
            return 14, (x - 269).to_bytes(2, "big")
        d, dext = nibble(number - last)
        l, lext = nibble(len(value))
        out += bytes([(d << 4) | l]) + dext + lext + value
        last = number
    return out


def build(mtype, code, mid, token, options=(), payload=b""):
    """Monta uma mensagem CoAP."""
    pdu = bytes([0x40 | (mtype << 4) | len(token), code]) + mid.to_bytes(2, "big") + token
    pdu += encode_options(list(options))
    if payload:
        pdu += b"\xff" + payload
    return pdu


def parse(b):
    """Lê uma mensagem CoAP e devolve os seus campos."""
    if len(b) < 4 or b[0] >> 6 != 1:
        return None
    mtype, tkl, code = (b[0] >> 4) & 3, b[0] & 0x0F, b[1]
    mid = int.from_bytes(b[2:4], "big")
    token = b[4:4 + tkl]
    pos, number, opts = 4 + tkl, 0, {}
    while pos < len(b) and b[pos] != 0xFF:
        d, l = b[pos] >> 4, b[pos] & 0x0F
        pos += 1
        if d == 13: d = b[pos] + 13; pos += 1
        elif d == 14: d = int.from_bytes(b[pos:pos + 2], "big") + 269; pos += 2
        if l == 13: l = b[pos] + 13; pos += 1
        elif l == 14: l = int.from_bytes(b[pos:pos + 2], "big") + 269; pos += 2
        number += d
        opts.setdefault(number, []).append(b[pos:pos + l])
        pos += l
    payload = b[pos + 1:] if pos < len(b) else b""
    return mtype, code, mid, token, opts, payload


def code_str(c):
    """Mostra o código CoAP no formato número.classe."""
    return f"{c >> 5}.{c & 0x1F:02d}"


class Link:
    """Abre uma ligação UDP ou DTLS-PSK para enviar e receber mensagens."""

    def __init__(self, host, port, secure, identity, key):
        """Abre a ligação ao servidor."""
        raw = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        raw.connect((host, port))
        self.secure = secure
        if not secure:
            self.sock = raw
            self.sock.settimeout(1.0)
            return
        try:
            from mbedtls import tls
        except ImportError:
            sys.exit("coaps:// needs: pip install python-mbedtls (Python 3.11 or 3.12)")
        self.tls = tls
        ctx = tls.ClientContext(tls.DTLSConfiguration(
            pre_shared_key=(identity, key.encode()), validate_certificates=False))
        from mbedtls.exceptions import TLSError
        self.sock = ctx.wrap_socket(raw, server_hostname=None)
        self.sock.settimeout(1.0)
        deadline = time.time() + 15
        while True:
            try:
                self.sock.do_handshake()
                break
            except (tls.WantReadError, tls.WantWriteError, socket.timeout):
                if time.time() > deadline:
                    sys.exit("DTLS handshake timed out (wrong PSK, wrong port or firewall)")
            except TLSError:
                sys.exit("DTLS handshake failed: wrong PSK or identity")
        self.sock.settimeout(1.0)
        print(f"DTLS session established (identity '{identity}')")

    def send(self, data):
        """Envia uma mensagem pela ligação."""
        self.sock.send(data)

    def recv(self):
        """Recebe uma mensagem ou devolve None se não chegar nada a tempo."""
        try:
            return self.sock.recv(2048)
        except socket.timeout:
            return None
        except ConnectionResetError:          # No Windows, pode indicar que a porta está fechada.
            return None
        except Exception as e:                # Trata os avisos de leitura do mbedtls como espera.
            if self.secure and isinstance(e, (self.tls.WantReadError, self.tls.WantWriteError)):
                return None
            raise


def request(link, code, path, payload=b"", observe=None, token=None):
    """Envia um pedido CON, tenta novamente se necessário e devolve a resposta."""
    token = token or os.urandom(4)
    mid = int.from_bytes(os.urandom(2), "big")
    opts = [(URI_PATH, seg.encode()) for seg in path.strip("/").split("/") if seg]
    if observe is not None:
        opts.append((OBSERVE, encode_uint(observe)))
    if payload:
        opts.append((CONTENT_FORMAT, encode_uint(JSON_FORMAT)))
    pdu = build(CON, code, mid, token, opts, payload)

    timeout = ACK_TIMEOUT
    for attempt in range(MAX_RETRANSMIT + 1):
        link.send(pdu)
        deadline = time.time() + timeout
        acked = False
        while time.time() < deadline or acked:
            d = link.recv()
            if d is None:
                if acked and time.time() > deadline + 30:
                    break
                continue
            m = parse(d)
            if m is None:
                continue
            mtype, rcode, rmid, rtoken, ropts, rpayload = m
            if mtype == ACK and rmid == mid and rcode == 0:
                acked = True  # O ACK vazio indica que a resposta chega à parte.
                continue
            if rtoken == token and rcode != 0:
                if mtype == CON:
                    link.send(build(ACK, 0, rmid, b""))
                return m
        timeout *= 2
        if attempt < MAX_RETRANSMIT:
            print(f"  no answer, retransmitting ({attempt + 1}/{MAX_RETRANSMIT})")
    sys.exit("No response from the board (check the IP, the URI scheme and the firewall)")


def main():
    """Lê os argumentos e executa a ação pedida."""
    ap = argparse.ArgumentParser(description="EcoNode CoAP client (observe/get/put)")
    ap.add_argument("action", choices=["observe", "get", "put"])
    ap.add_argument("uri", help="coap://<ip>/econode/1036/data or coaps://...")
    ap.add_argument("payload", nargs="?", default="", help="JSON body for put")
    ap.add_argument("--key", help="PSK for coaps:// (coap_psk_key of the board)")
    ap.add_argument("--identity", default="econode-1036", help="PSK identity")
    args = ap.parse_args()

    u = urlparse(args.uri)
    secure = u.scheme == "coaps"
    if u.scheme not in ("coap", "coaps") or not u.hostname:
        sys.exit("URI must be coap://host/path or coaps://host/path")
    if secure and not args.key:
        sys.exit("coaps:// needs --key")
    port = u.port or (5684 if secure else 5683)
    link = Link(u.hostname, port, secure, args.identity, args.key or "")

    if args.action == "get":
        m = request(link, GET, u.path)
        print(f"{code_str(m[1])} {m[5].decode('utf-8', 'replace')}")
        return
    if args.action == "put":
        m = request(link, PUT, u.path, args.payload.encode())
        print(f"{code_str(m[1])} (result in GET {u.path} or in the config echo)")
        return

    # Inicia a subscrição para receber avisos.
    token = os.urandom(4)
    m = request(link, GET, u.path, observe=0, token=token)
    mtype, code, mid, tok, opts, payload = m
    if OBSERVE not in opts:
        print(f"{code_str(code)} {payload.decode('utf-8', 'replace')}")
        sys.exit("The board did not accept the subscription (no Observe option in the answer)")
    print(f"{time.strftime('%H:%M:%S')} subscribed ({code_str(code)}): {payload.decode('utf-8', 'replace')}")
    try:
        while True:
            d = link.recv()
            if d is None:
                continue
            n = parse(d)
            if n is None:
                continue
            mtype, code, mid, tok, opts, payload = n
            if mtype == CON:
                link.send(build(ACK, 0, mid, b""))    # Confirma o aviso recebido (RF14).
            if tok != token:
                continue
            obs = int.from_bytes(opts.get(OBSERVE, [b""])[0], "big") if OBSERVE in opts else None
            kind = "CON" if mtype == CON else "NON" if mtype == NON else "ACK"
            print(f"{time.strftime('%H:%M:%S')} notification {kind} obs={obs} {code_str(code)}: "
                  f"{payload.decode('utf-8', 'replace')}")
    except KeyboardInterrupt:
        try:
            request(link, GET, u.path, observe=1, token=token)
        except SystemExit:
            pass
        print("\nSubscription cancelled")


if __name__ == "__main__":
    main()