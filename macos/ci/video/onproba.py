#!/usr/bin/env python3
"""A video_check.py önpróbája Mac nélkül: utánzott program (híd és videófolyamat). A jót jónak, a szándékosan rosszat hibának
kell mondania; így egy GitHub-futás nem a próba saját hibáján bukik el.    onproba.py"""
import hashlib
import json
import os
import signal
import socket
import sys
import tempfile
import threading
import time

import video_check as vc

GYORS = 0.15   # a várakozások ennyiszeresek


class Program:
    """Az Aqulify hídja és filmje, ahogy kívülről látszik."""

    def __init__(self, rossz=""):
        self.rossz, self.srv, self.port = rossz, None, 0
        self.app, self.szolg, self.kov = 0, 0, 100
        self.konyvtar = False
        self.alap()

    def alap(self):
        self.token, self.status, self.hely, self.t0, self.error, self.full, self.hossz, self.zene, self.lefagy = 0, "idle", 0.0, 0.0, "", False, 60, False, 0

    def indul(self):
        self.alap()
        self.kov += 10
        self.app = self.kov
        self.srv = socket.create_server(("127.0.0.1", self.port))
        self.port = self.srv.getsockname()[1]
        self.kapcs = []
        threading.Thread(target=self.fogad, args=(self.srv,), daemon=True).start()
        threading.Thread(target=self.ora, args=(self.app,), daemon=True).start()

    def leall(self):
        self.app = 0
        if self.rossz != "arva":
            self.szolg = 0
        self.srv.shutdown(socket.SHUT_RDWR)   # az accept-ben váró szál is elengedi a portot
        self.srv.close()
        for c in self.kapcs:
            try:
                c.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            c.close()

    def fogad(self, srv):
        while True:
            try:
                c, _ = srv.accept()
            except OSError:
                return
            fej = b""
            while b"\r\n\r\n" not in fej:
                fej += c.recv(4096)
            k = [s.split(b": ")[1] for s in fej.split(b"\r\n") if s.startswith(b"Sec-WebSocket-Key")][0]
            import base64
            v = base64.b64encode(hashlib.sha1(k + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest()).decode()
            c.sendall(f"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: {v}\r\n\r\n".encode())
            self.kapcs.append(c)
            self.allapot()
            threading.Thread(target=self.olvas, args=(c, fej.split(b"\r\n\r\n", 1)[1]), daemon=True).start()

    def kuld(self, m):
        d = json.dumps(m).encode()
        f = bytes([0x81]) + (bytes([len(d)]) if len(d) < 126 else bytes([126]) + len(d).to_bytes(2, "big")) + d
        for c in list(self.kapcs):
            try:
                c.sendall(f)
            except OSError:
                pass

    def olvas(self, c, buf):
        try:
            while True:
                while len(buf) < 2 or len(buf) < 2 + (2 if buf[1] & 0x7F == 126 else 0) + 4 + (int.from_bytes(buf[2:4], "big") if buf[1] & 0x7F == 126 else buf[1] & 0x7F):
                    d = c.recv(65536)
                    if not d:
                        return
                    buf += d
                n, i = buf[1] & 0x7F, 2
                if n == 126:
                    n, i = int.from_bytes(buf[2:4], "big"), 4
                k = buf[i:i + 4]
                m = bytes(b ^ k[j % 4] for j, b in enumerate(buf[i + 4:i + 4 + n]))
                buf = buf[i + 4 + n:]
                self.keres(json.loads(m))
        except OSError:
            pass

    def most(self):
        return self.hely + ((time.monotonic() - self.t0) / GYORS if self.status == "playing" else 0)

    def keres(self, m):
        t = m["type"]
        if t == "queue_play":
            if not self.konyvtar:
                self.error = "" if self.rossz == "nema" else "no_player"
                self.kuld({"type": "queue_result", "error": self.error})
                return
            self.szolg = self.szolg or self.kov + 1
            self.token += 1
            self.zene, self.error, self.hossz = False, "", 5 if "rovid" in m["paths"][0] else 60
            self.status, self.hely, self.t0 = "playing", 0.0, time.monotonic()
        elif t == "player_open":
            if self.rossz == "osszeomlik" and self.status == "playing":
                return self.leall()
            self.zene = self.rossz != "elnemul"
            if self.status == "playing":
                self.status = "idle"
        elif t == "media" and m["action"] == "pause":
            self.hely, self.status = self.most(), "paused"
        elif t == "media" and m["action"] == "play":
            self.status, self.t0 = "playing", time.monotonic()
        elif t == "media" and m["action"] == "seek":
            self.hely, self.t0 = float(m["position"]), time.monotonic()
        elif t == "video_set":
            if m["key"] == "fullscreen":
                self.full = m["value"] and self.rossz != "nem-teljes"
        self.allapot()

    def allapot(self):
        self.kuld({"type": "state", "caps": ["video"]})
        self.kuld({"type": "video_state", "host": True, "ready": self.konyvtar, "token": self.token, "status": self.status, "position": self.most(), "playing": self.status == "playing",
                   "fullscreen": self.full, "features": ["remember"], **({"error": self.error} if self.error else {})})
        self.jelent()

    def jelent(self):
        hely = 7.0 if self.rossz == "nem-halad" else self.most()
        self.kuld({"type": "status", "media": {"playing": self.zene or self.status == "playing", "position": hely, **({} if self.zene or not self.token else {"kind": "video"})}})

    def ora(self, app):
        while self.app == app:
            if self.lefagy and time.monotonic() > self.lefagy:
                self.lefagy, self.szolg, self.status, self.error = 0, 0, "error", "failed"
                self.allapot()
            if self.status == "playing" and self.most() >= self.hossz:
                self.hely, self.status = self.hossz, "ended"
                self.allapot()
            self.jelent()   # mint a valódi: a video_state csak változáskor megy
            time.sleep(0.02)


class UtanzottGep:
    def __init__(self, p):
        self.p, self.kepek, self.ido = p, {}, 0.0

    def indit(self): self.p.indul()
    def pid(self, mi="Aqulify"): return self.p.app if mi == "Aqulify" else self.p.szolg
    def van_konyvtar(self): return self.p.konyvtar

    def jel(self, pid, s):
        if pid == self.p.app:
            return self.p.leall() if not (self.p.rossz == "nem-lep-ki" and s == signal.SIGTERM) else None
        if self.p.rossz == "nem-jelez":
            return None
        self.p.lefagy = time.monotonic() + (0.05 if s == signal.SIGSEGV else 6 * GYORS)

    def ablakkep(self, fajl, pid):
        if self.p.rossz == "nincs-ablak" or pid != self.p.app:
            return None
        self.kep(fajl)
        return ((1024, 768) if self.p.full and self.p.rossz != "kicsi" else (980, 660)), (1024, 768)

    def kep(self, fajl):
        kesik = {"kesik": 1.2, "nagyon-kesik": 2.5}.get(self.p.rossz, 0.0)
        self.kepek[fajl] = (30 if self.p.rossz == "all" else max(0, int((self.p.most() - kesik) * 30)), self.p.full)
        time.sleep(0.02)

    def olvas(self, fajl, teljes):
        k, full = self.kepek[fajl]
        egesz = fajl.endswith("-kepernyo.png")
        if not egesz and self.p.rossz in ("ures", "ures-takart"):
            return {"ok": False, "ures": True, "hiba": "a kép üres"}
        if self.p.rossz in ("fekete", "kicsi") or egesz and self.p.rossz in ("takart", "ures-takart"):
            return {"ok": False, "hiba": "a film felső (bíbor) sávja nem látszik"}
        return {"ok": True, "kocka": k} if full or not teljes else {"ok": False, "hiba": "nem tölti ki a képernyőt"}

    def visszakovetes(self, fajl, pid): pass

    def cpu(self, pid):
        self.ido += 3.0 if self.p.rossz == "porog" else 0.01
        return self.ido


def fut(rossz):
    p = Program(rossz)
    g = UtanzottGep(p)
    # a híd ideje a valóságos: a gyorsítás a program óráján és a várakozásokon is ugyanannyi
    vc.Hid.ORA = GYORS
    with tempfile.TemporaryDirectory() as t:
        s = socket.create_server(("127.0.0.1", 0))
        p.port = s.getsockname()[1]
        s.close()
        pr = vc.Proba(p.port, t, g, "film.mkv", "rovid.mkv", "zene.wav", GYORS)
        valodi = pr.allit
        # a „saját sebességén” állítás valós időt mér: itt a program gyorsított, ezért csak azt nézzük, hogy halad
        pr.allit = lambda nev, ok, reszlet="", kotelezo=True: valodi(nev, float(str(reszlet).split()[0]) > 1 if nev.startswith("A film a saját") else ok, reszlet, kotelezo)
        ki = sys.stdout
        naplo = open(os.path.join(t, "ki.txt"), "w", encoding="utf-8")
        sys.stdout = naplo
        try:
            kod = pr.fut(("konyvtar_nelkul",))
            p.konyvtar = True
            kod |= pr.fut(vc.Proba.RESZEK[1:])
        finally:
            sys.stdout = ki
            naplo.close()
        tabla = open(os.path.join(t, "eredmeny.md"), encoding="utf-8").read()
        if p.app:
            p.leall()
    return kod, [x[0] for x in pr.sorok if not x[1]], tabla


# a rossz viselkedés -> (az állítás eleje, amelyiknek jeleznie kell; a várt kilépési kód: a figyelmeztetés 0)
VART = {"": (None, 0), "nema": ("Könyvtár nélkül a film hibát", 1), "fekete": ("Képernyőkép: ablak", 1), "all": ("Képernyőkép: ablak", 1), "kesik": ("A kép ott tart", 0),
        "nagyon-kesik": ("A kép ott tart", 1), "takart": (None, 0), "ures": (None, 0), "nincs-ablak": (None, 0), "ures-takart": ("Képernyőkép: ablak", 0), "kicsi": ("Képernyőkép: teljes", 1),
        "nem-teljes": ("A teljes képernyőt", 1), "nem-halad": ("A film a saját sebességén", 1), "nem-jelez": ("osszeomlas: a program jelzi", 1), "elnemul": ("Más hang film közben, 1.: a zene", 1),
        "osszeomlik": ("Más hang film közben, 1.: a zene", 1), "nem-lep-ki": ("Film közben is kilép", 1), "arva": ("Nem marad árva", 1), "porog": ("A végén a videófolyamat pihen", 0)}

if __name__ == "__main__":
    hiba = 0
    for rossz, (vart, vart_kod) in VART.items():
        kod, bukott, tabla = fut(rossz)
        jo = kod == vart_kod and (not bukott if vart is None else any(b.startswith(vart) for b in bukott))
        # a tartalékkép használata a táblában látszódjon akkor is, ha minden jó
        if rossz in ("ures", "nincs-ablak") and "a teljes képernyőről" not in tabla:
            jo = False
        print(("OK    " if jo else "HIBA  ") + (rossz or "minden jó") + f" (kód {kod}, {len(bukott)} bukott)", flush=True)
        if not jo:
            hiba = 1
            print(tabla if vart is None else bukott)
        elif not rossz:
            print(tabla)
    sys.exit(hiba)
