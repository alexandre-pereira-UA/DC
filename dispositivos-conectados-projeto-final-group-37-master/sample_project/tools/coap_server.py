
import json
import socket
import sys
import time
from collections import OrderedDict

CON, NON, ACK, RST = 0, 1, 2, 3
POST = 0x02
CHANGED = 0x44          
BAD_REQUEST = 0x80      
NOT_FOUND = 0x84        
URI_PATH = 11
EXPECTED_PATH = ["econode", "1036", "data"]
STATE_PATH = ["econode", "1036", "config", "state"]


def parse(datagram):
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


def ack(mid, token, code):
    """Empty-payload ACK with a piggybacked response code, same MID and token."""
    return bytes([0x40 | (ACK << 4) | len(token), code]) + mid.to_bytes(2, "big") + token


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 5683
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("0.0.0.0", port))
    sock.settimeout(1.0)       
    print(f"CoAP server on udp/{port}, POST /{'/'.join(EXPECTED_PATH)}  (Ctrl+C to stop)")

    recent = OrderedDict()     
    last_seq = None
    while True:
        try:
            datagram, addr = sock.recvfrom(2048)
        except socket.timeout:
            continue
        msg = parse(datagram)
        if msg is None:
            continue
        mtype, code, mid, token, path, payload = msg

        if mtype == CON and (addr, mid) in recent:
            sock.sendto(recent[(addr, mid)], addr)     
            print(f"  duplicate CON mid={mid} from {addr[0]}: ACK sent again")
            continue

        if code == POST and path == STATE_PATH:
            print(f"{time.strftime('%H:%M:%S')} config echo: {payload.decode('utf-8', 'replace')}")
            reply = ack(mid, token, CHANGED)
        elif code != POST or path != EXPECTED_PATH:
            reply = ack(mid, token, NOT_FOUND)
        else:
            try:
                data = json.loads(payload.decode("utf-8"))
                seq = data.get("seq")
                note = ""
                if last_seq is not None and isinstance(seq, int):
                    if seq <= last_seq:
                        note = "  (resent after a lost ACK or a reconnection)"
                    elif seq != last_seq + 1:
                        note = f"  (jump from {last_seq})"
                if isinstance(seq, int) and (last_seq is None or seq > last_seq):
                    last_seq = seq
                print(f"{time.strftime('%H:%M:%S')} mid={mid} token={token.hex()} seq={seq} "
                      f"pending={data.get('pending')} T={data.get('temp_c')} H={data.get('hum_pct')} "
                      f"utc={data.get('utc')}{note}")
                reply = ack(mid, token, CHANGED)
            except (UnicodeDecodeError, json.JSONDecodeError):
                reply = ack(mid, token, BAD_REQUEST)

        if mtype == CON:
            sock.sendto(reply, addr)
            recent[(addr, mid)] = reply
            if len(recent) > 256:
                recent.popitem(last=False)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nCoAP server stopped")