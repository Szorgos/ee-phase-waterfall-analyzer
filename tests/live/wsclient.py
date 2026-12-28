"""Minimális WebSocket-kliens a motor hídjához (szöveges keretek), a tesztekhez."""
import base64, json, os, socket, struct, subprocess, sys

def aq_port():
    """A próbált motor portja az AQ_PORT környezeti változóból. Alapérték szándékosan nincs: a 47810-es port a
    telepített motoré, a teszt oda nem kapcsolódhat (egy kézzel indított teszt a valódi beállításokat írná át).
    A tesztkeret (multiout_live.sh stb.) kifejezetten megadja a saját motorja portját."""
    v = os.environ.get("AQ_PORT", "").strip()
    if not v.isdigit():
        sys.stderr.write("AQ_PORT nincs megadva; a telepített motor portjára (47810) a teszt nem kapcsolódik. "
                         "Add meg a saját, elszigetelt motorod portját (pl. AQ_PORT=47892), vagy indítsd a tesztet "
                         "a tests/live/multiout_live.sh kereten át.\n")
        sys.exit(2)
    return int(v)

def parse_pw_dump(text):
    """A pw-dump kimenetének objektumai. Ha a gráf a kiírás közben változik, a pw-dump a teljes lista után további JSON-tömbökben
    adja a változásokat: egy objektumnak az utolsó leírása érvényes, a null infójú megszűnt."""
    dec, objs, i = json.JSONDecoder(), {}, 0
    while True:
        while i < len(text) and text[i].isspace():
            i += 1
        if i >= len(text):
            return list(objs.values())
        part, i = dec.raw_decode(text, i)
        for o in part:
            if "info" in o and o["info"] is None:
                objs.pop(o.get("id"), None)
            else:
                objs[o.get("id")] = o


def pw_dump():
    return parse_pw_dump(subprocess.run(["pw-dump"], capture_output=True, text=True).stdout)


class WS:
    def __init__(self, port, path="/"):
        self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
        key = base64.b64encode(os.urandom(16)).decode()
        self.s.sendall((f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                        f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        buf = b""
        while b"\r\n\r\n" not in buf:
            c = self.s.recv(4096)
            if not c: raise EOFError('a motor nem válaszol')
            buf += c
        assert buf.startswith(b"HTTP/1.1 101"), buf[:80]
        self.buf = buf.split(b"\r\n\r\n", 1)[1]

    def send(self, obj):
        data = json.dumps(obj).encode()
        hdr = bytearray([0x81])
        n = len(data)
        if n < 126: hdr.append(0x80 | n)
        elif n < 65536: hdr += bytes([0x80 | 126]) + struct.pack(">H", n)
        else: hdr += bytes([0x80 | 127]) + struct.pack(">Q", n)
        mask = os.urandom(4)
        self.s.sendall(bytes(hdr) + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

    def send_binary(self, data):
        hdr = bytearray([0x82])
        n = len(data)
        if n < 126: hdr.append(0x80 | n)
        elif n < 65536: hdr += bytes([0x80 | 126]) + struct.pack(">H", n)
        else: hdr += bytes([0x80 | 127]) + struct.pack(">Q", n)
        mask = os.urandom(4)
        self.s.sendall(bytes(hdr) + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

    def _read(self, n):
        while len(self.buf) < n:
            c = self.s.recv(65536)
            if not c: raise EOFError
            self.buf += c
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def recv(self):
        b0, b1 = self._read(2)
        n = b1 & 0x7F
        if n == 126: n = struct.unpack(">H", self._read(2))[0]
        elif n == 127: n = struct.unpack(">Q", self._read(8))[0]
        payload = self._read(n)
        return b0 & 0x0F, payload

    def wait_type(self, t, limit=200):
        for _ in range(limit):
            op, p = self.recv()
            if op == 1:
                try: m = json.loads(p)
                except Exception: continue
                if m.get("type") == t: return m
        return None
