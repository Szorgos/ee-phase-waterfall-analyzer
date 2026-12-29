#!/usr/bin/env python3
"""CI: a film próbája a kész, telepített Aqulifyban, valódi libmpv-vel (Homebrew). A programot a hídján át vezérli, ahogy a
telefon teszi; a képet képernyőképről olvassa (kepolvaso.py), a mintafilm minden kockája a sorszámát viseli (minta.sh).

    video_check.py <port> <eredmény mappa> [--csak <részek vesszővel>]

Egy hibás rész nem állítja meg a többit: egy futásból minden kiderüljön. A végén eredmeny.md; kilépési kód: 0, ha minden
kötelező állítás jó. Helyi önpróba, utánzott programmal: onproba.py."""
import base64
import json
import math
import os
import signal
import socket
import struct
import subprocess
import sys
import threading
import time
import wave

ITT = os.path.dirname(os.path.abspath(__file__))
APP = "/Applications/Aqulify.app"
VIDEO = "io.github.szorgos.Aqulify.video"
LIB = "/opt/homebrew/lib/libmpv.2.dylib"


class Hid(threading.Thread):
    """Egy kapcsolat a program hídjához; az üzenetek fajtánként a legutóbbi szerint."""

    def __init__(self, port):
        super().__init__(daemon=True)
        self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.s.sendall((f"GET / HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                        f"Sec-WebSocket-Key: {base64.b64encode(os.urandom(16)).decode()}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        self.buf = b""
        while b"\r\n\r\n" not in self.buf:
            self.buf += self._recv()
        head, self.buf = self.buf.split(b"\r\n\r\n", 1)
        if b" 101 " not in head.split(b"\r\n")[0]:
            raise OSError("nem WebSocket válasz")
        self.s.settimeout(None)
        self.last, self.at, self.zar = {}, {}, threading.Lock()
        self.send({"type": "hello", "client": "video_check"})
        self.send({"type": "subscribe", "spectrum": 0})
        self.start()

    def _recv(self):
        d = self.s.recv(65536)
        if not d:
            raise EOFError
        return d

    def _need(self, n):
        while len(self.buf) < n:
            self.buf += self._recv()
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def send(self, m):
        d = json.dumps(m).encode()
        k = os.urandom(4)
        n = len(d)
        fej = bytes([0x81]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + n.to_bytes(2, "big")) + k
        with self.zar:
            self.s.sendall(fej + bytes(b ^ k[i % 4] for i, b in enumerate(d)))

    def run(self):
        try:
            while True:
                b0, b1 = self._need(2)
                n = b1 & 0x7F
                n = int.from_bytes(self._need(2), "big") if n == 126 else int.from_bytes(self._need(8), "big") if n == 127 else n
                d = self._need(n)
                if b0 & 0x0F != 1:
                    continue
                m = json.loads(d)
                self.at[m.get("type")] = time.monotonic()
                self.last[m.get("type")] = m
        except (EOFError, OSError, ValueError):
            pass

    def video(self):
        return self.last.get("video_state") or {}

    ORA = 1.0   # az önpróba gyorsítja

    def hely(self):
        """A film mostani helye a frissebb jelentésből. A video_state csak változáskor jön, a status másodpercenként."""
        v, m = self.video(), (self.last.get("status") or {}).get("media") or {}
        if m.get("kind") == "video" and self.at["status"] > self.at.get("video_state", 0):
            v, mikor = m, self.at["status"]
        else:
            mikor = self.at.get("video_state", 0)
        return v.get("position", 0) + ((time.monotonic() - mikor) / self.ORA if v.get("playing") else 0)


class Gep:
    """Amit a próba a géppel tesz; az önpróba ezt utánozza."""

    def indit(self):
        subprocess.run(["open", APP], timeout=60)

    def pid(self, mi="Aqulify"):
        r = subprocess.run(["pgrep", "-x", mi] if mi == "Aqulify" else ["pgrep", "-f", mi + ".xpc/Contents/MacOS"], capture_output=True, text=True).stdout.split()
        return int(r[0]) if r else 0

    def jel(self, pid, s):
        os.kill(pid, s)

    def kep(self, fajl):
        """A teljes képernyő."""
        subprocess.run(["screencapture", "-x", fajl], timeout=30)

    def ablakkep(self, fajl, pid):
        """Csak a program ablaka, a fölötte álló idegen ablakok (engedélykérés) nélkül. Vissza: (ablak, képernyő) mérete vagy None."""
        try:
            r = subprocess.run([os.path.join(os.environ.get("RUNNER_TEMP", "/tmp"), "ablak"), str(pid)], capture_output=True, text=True, timeout=10).stdout.split()
        except OSError:
            return None
        if len(r) != 5:
            return None
        subprocess.run(["screencapture", "-x", "-o", "-l", r[0], fajl], timeout=30)
        return ((int(r[1]), int(r[2])), (int(r[3]), int(r[4]))) if os.path.exists(fajl) else None

    def olvas(self, fajl, teljes):
        r = subprocess.run([sys.executable, os.path.join(ITT, "kepolvaso.py"), fajl] + (["--teljes"] if teljes else []), capture_output=True, text=True, timeout=120)
        try:
            return json.loads(r.stdout.strip().splitlines()[-1])
        except (ValueError, IndexError):
            return {"ok": False, "hiba": (r.stderr or "nincs válasz")[-160:]}

    def visszakovetes(self, fajl, pid):
        """Hol áll a folyamat minden szála (a háttérben fut, 1 s). Rendszergazdaként biztosan belelát."""
        if pid:
            subprocess.Popen(["bash", "-c", '(lsof -n -P -p "$1"; ps -M -p "$1") > "$2.fajlok" 2>&1 & sudo -n sample "$1" 1 -file "$2" && sudo -n chmod a+r "$2" || sample "$1" 1 -file "$2"', "_", str(pid), fajl],
                             stdout=open(fajl + ".ki", "w"), stderr=subprocess.STDOUT)

    def cpu(self, pid):
        """A folyamat eddigi processzorideje (s)."""
        t = subprocess.run(["ps", "-o", "time=", "-p", str(pid)], capture_output=True, text=True).stdout.strip()
        s = 0.0
        for x in t.replace("-", ":").split(":"):
            s = s * 60 + float(x or 0)
        return s

    def van_konyvtar(self):
        return os.path.exists(LIB)


class Proba:
    def __init__(self, port, ki, gep, film, rovid, zene, lassu=1.0):
        self.port, self.ki, self.gep, self.film, self.rovid, self.zene, self.lassu = port, ki, gep, film, rovid, zene, lassu
        self.sorok, self.h, self.appid, self.nyomok = [], None, 0, 0

    def allit(self, nev, ok, reszlet="", kotelezo=True):
        self.sorok.append((nev, ok, kotelezo, str(reszlet)))
        print(f"  [{'OK' if ok else 'HIBA' if kotelezo else 'figyelmeztetés'}] {nev}{': ' + str(reszlet) if reszlet != '' else ''}", flush=True)
        if not ok and os.environ.get("GITHUB_ACTIONS"):
            print(f"::{'error' if kotelezo else 'warning'} title=Videó::{nev}: {reszlet}", flush=True)
        return ok

    def var(self, f, mp):
        veg = time.monotonic() + mp * self.lassu
        while time.monotonic() < veg:
            if f():
                return True
            time.sleep(0.05)
        return bool(f())

    def alszik(self, mp):
        time.sleep(mp * self.lassu)

    # ---------------------------------------------------------------- a program
    def nyit(self):
        self.gep.indit()

        def kapcs():
            try:
                self.h = Hid(self.port)
                return True
            except (OSError, EOFError):
                return False
        if not self.allit("A program elindul", self.var(kapcs, 60)):
            return False
        self.appid = self.gep.pid()
        self.h.send({"type": "video_set", "key": "resume", "value": False})   # minden film az elejétől
        return self.allit("Az ablak felülete jelentkezik, a videó be van kötve", self.var(lambda: self.h.video().get("host"), 60), "videó: %s" % ("video" in (self.h.last.get("state") or {}).get("caps", [])))

    def zar(self):
        pid = self.gep.pid()
        if pid:
            self.gep.jel(pid, signal.SIGTERM)
        ok = self.var(lambda: not self.gep.pid(), 10)
        if not ok:
            self.gep.jel(self.gep.pid(), signal.SIGKILL)
        return ok

    def jatszik(self, mi="A film elindul", mp=45, film=None):
        t = time.monotonic()
        regi = self.h.video().get("token", 0)
        self.h.send({"type": "queue_play", "source": "files", "paths": [film or self.film]})
        megy = lambda: self.h.video().get("status") == "playing" and self.h.video().get("playing") and self.h.video().get("token") != regi
        ok = self.var(lambda: megy() or self.hibas_film(regi), 3)
        if not megy():   # a felügyelő 6 s után leállítja a lefagyott folyamatot: előtte kell megnézni, hol áll
            self.nyomok += 1
            if self.nyomok <= 3:
                for nev, pid in (("video", self.gep.pid(VIDEO)), ("aqulify", self.gep.pid())):
                    self.gep.visszakovetes(os.path.join(self.ki, f"nem-megy-{self.nyomok}-{nev}.txt"), pid)
            self.var(lambda: megy() or self.hibas_film(regi), mp - 3)
        ok = megy()
        v = self.h.video()
        return self.allit(mi, ok, "%.1f s, %s%s" % (time.monotonic() - t, v.get("status"), ", hiba: " + v["error"] if v.get("error") else ""))

    def hibas_film(self, regi):
        """Az új film hibával leállt: nincs mire várni."""
        v = self.h.video()
        return v.get("status") == "error" and v.get("token") != regi

    def kepek(self, nev, db=5, teljes=False):
        """Olvasható-e a film az ablakban, halad-e, és a hely a kockához képest hol tart. Ha az ablakról nem készül használható
        kép, a teljes képernyő a tartalék; azt más ablak takarhatja, ezért onnan a hiba csak figyelmeztetés."""
        ablak, egesz = [], []
        for i in range(db):
            f, g = (os.path.join(self.ki, f"{nev}-{i + 1}{v}.png") for v in ("", "-kepernyo"))
            t0 = self.h.hely()
            m = self.gep.ablakkep(f, self.appid)
            t1 = self.h.hely()
            self.gep.kep(g)
            ablak.append((f, m, t0, t1))
            egesz.append((g, t1, self.h.hely()))
            self.alszik(0.4)

        def egy(f, m):
            if not m:
                return {"ok": False, "ures": True, "hiba": "az ablakról nem készült kép"}
            if teljes and (m[0][0] < m[1][0] * 0.98 or m[0][1] < m[1][1] * 0.9):
                return {"ok": False, "hiba": "az ablak nem tölti ki a képernyőt: %s / %s" % m}
            return self.gep.olvas(f, teljes)
        r = [(egy(f, m), a, b) for f, m, a, b in ablak]
        kot, honnan = True, ""
        if not any(x.get("ok") for x, _, _ in r):
            r2 = [(self.gep.olvas(g, teljes), a, b) for g, a, b in egesz]
            if all(x.get("ures") for x, _, _ in r) or any(x.get("ok") for x, _, _ in r2):
                honnan = "; a teljes képernyőről, mert az ablak képe: %s" % sorted({x.get("hiba", "") for x, _, _ in r})
                r, kot = r2, False
        if kot and any(x.get("ok") for x, _, _ in r):   # egy marad belőlük: mi állt az ablak fölött
            for g, _, _ in egesz[1:]:
                if os.path.exists(g):
                    os.remove(g)
        jo = [(x["kocka"] / 30, a, b) for x, a, b in r if x.get("ok")]
        halad = len(jo) > 1 and all(q[0] > p[0] for p, q in zip(jo, jo[1:]))
        hibak = sorted({x.get("hiba", "") for x, _, _ in r if not x.get("ok")})
        self.allit("Képernyőkép: " + nev, len(jo) * 5 >= db * 3 and halad, f"{len(jo)}/{db} olvasható, kockák: {[round(k * 30) for k, _, _ in jo]}" + (f"; {hibak}" if hibak else "") + honnan, kot)
        # a kép készítése is időbe telik: a kocka helye a felvétel előtti és utáni hely közé essen, 0,4 s ráhagyással.
        # A gép szoftveresen rajzol, ott ennél több is lehet: az figyelmeztetés, 1,5 s fölött hiba
        ki = [round(min(k - a, 0) + max(k - b, 0), 2) for k, a, b in jo]
        if ki:
            legt = max(abs(x) for x in ki)
            self.allit("A kép ott tart, ahol a program mondja: " + nev, legt < 0.4, f"eltérés: {ki} s", legt > 1.5)

    # ---------------------------------------------------------------- a részek
    def resz_konyvtar_nelkul(self):
        if self.gep.van_konyvtar():
            return self.allit("Könyvtár nélkül", True, "kihagyva: a könyvtár már a gépen van", False)
        if not self.nyit():
            return
        self.h.send({"type": "queue_play", "source": "files", "paths": [self.film]})
        hiba = lambda: (self.h.last.get("queue_result") or {}).get("error") or self.h.video().get("error")
        self.allit("Könyvtár nélkül a film hibát jelez", self.var(lambda: hiba() == "no_player", 40), hiba())
        self.allit("Könyvtár nélkül a zene szól", self.zenel())
        self.allit("Kilép", self.zar())

    def zenel(self):
        self.h.send({"type": "player_open", "path": self.zene})
        m = lambda: (self.h.last.get("status") or {}).get("media") or {}
        ok = self.var(lambda: m().get("playing") and m().get("kind") != "video", 10)
        self.alszik(1.5)
        return ok and bool(m().get("playing"))

    def resz_inditas(self):
        """Vizsgálathoz: csak az AQ_FILM elindítása, semmi más."""
        if not self.nyit():
            return
        self.var(lambda: self.h.video().get("ready"), 60)
        if self.jatszik("A film elindul (%s)" % os.path.basename(os.environ["AQ_FILM"]), 20, os.environ["AQ_FILM"]):
            self.alszik(3)
        self.kep_hibanal("vege")
        self.zar()

    def resz_film(self):
        if not self.nyit():
            return
        self.allit("A videófolyamat a könyvtárral elindul", self.var(lambda: self.h.video().get("ready"), 60), "képességek: %s" % self.h.video().get("features"))
        if not self.jatszik():
            return self.kep_hibanal("nem-indul")
        self.alszik(3)
        self.kepek("ablak")
        a, t = self.h.hely(), time.monotonic()
        self.alszik(6)
        halad = self.h.hely() - a
        self.allit("A film a saját sebességén halad", abs(halad - (time.monotonic() - t)) < 0.6, "%.2f s %.2f s alatt" % (halad, time.monotonic() - t))
        self.h.send({"type": "media", "action": "pause"})
        all_ = self.var(lambda: self.h.video().get("status") == "paused", 5)
        a = self.h.hely()
        self.alszik(1.5)
        self.allit("Szünet", all_ and abs(self.h.hely() - a) < 0.2)
        self.h.send({"type": "media", "action": "play"})
        self.allit("Folytatás", self.var(lambda: self.h.video().get("playing"), 8))
        self.h.send({"type": "media", "action": "seek", "position": 30})
        self.allit("Tekerés", self.var(lambda: self.h.video().get("playing") and 29.5 < self.h.hely() < 36, 10), "%.1f s" % self.h.hely())
        self.alszik(1.5)
        self.kepek("tekeres-utan", 3)
        self.h.send({"type": "video_set", "key": "fullscreen", "value": True})
        self.allit("A teljes képernyőt a motor is látja", self.var(lambda: self.h.video().get("fullscreen"), 12))
        self.alszik(2)
        self.kepek("teljes", 3, True)
        self.h.send({"type": "video_set", "key": "fullscreen", "value": False})
        self.allit("Vissza ablakba", self.var(lambda: not self.h.video().get("fullscreen"), 12))
        self.allit("A program végig ugyanaz", self.gep.pid() == self.appid)

    def kep_hibanal(self, nev):
        self.gep.kep(os.path.join(self.ki, nev + ".png"))

    def hibas(self, nev, jel, mp):
        if self.h.video().get("status") != "playing" and not self.jatszik(nev + ": előtte szól a film"):
            return
        self.alszik(1)
        sz = self.gep.pid(VIDEO)
        if not self.allit(nev + ": a videófolyamat külön fut", sz and sz != self.appid, sz):
            return
        self.gep.jel(sz, jel)
        self.allit(nev + ": a program jelzi", self.var(lambda: self.h.video().get("status") == "error", mp), self.h.video().get("error"))
        self.kep_hibanal(nev)
        self.allit(nev + ": a program él, és a zene szól", self.gep.pid() == self.appid and self.zenel())
        self.jatszik(nev + ": a film újraindul")

    def resz_osszeomlas(self):
        self.hibas("osszeomlas", signal.SIGSEGV, 10)

    def resz_lefagyas(self):
        self.hibas("lefagyas", signal.SIGSTOP, 15)

    def resz_mas_hang(self):
        """A mérőjel, a fájl és a rádió a híd szálán indul, miközben a film még a kimeneten szól."""
        for i in range(3):
            if not self.jatszik(f"Más hang film közben, {i + 1}.: előtte szól a film"):
                return
            self.alszik(1 + i * 0.7)
            self.allit(f"Más hang film közben, {i + 1}.: a zene elveszi és szól", self.zenel() and self.gep.pid() == self.appid)
            self.allit(f"Más hang film közben, {i + 1}.: a film leállt", self.var(lambda: self.h.video().get("status") in ("idle", "error"), 5), self.h.video().get("status"))

    def resz_vege(self):
        if not self.jatszik("A rövid film elindul", film=self.rovid):
            return
        self.allit("A film végigmegy", self.var(lambda: self.h.video().get("status") in ("ended", "idle"), 20), self.h.video().get("status"))
        self.alszik(3)
        sz = self.gep.pid(VIDEO)
        a, t = self.gep.cpu(sz) if sz else 0, time.monotonic()
        self.alszik(10)
        b = self.gep.cpu(sz) if sz else 0
        self.allit("A végén a videófolyamat pihen", b - a < 0.2, "%.2f s processzoridő %.0f s alatt" % (b - a, time.monotonic() - t), False)

    def resz_kilepes(self):
        if not self.jatszik("Kilépés előtt szól a film"):
            return
        self.alszik(1)
        t = time.monotonic()
        self.allit("Film közben is kilép", self.zar(), "%.1f s" % (time.monotonic() - t))
        self.allit("Nem marad árva videófolyamat", self.var(lambda: not self.gep.pid(VIDEO), 20))

    RESZEK = ("konyvtar_nelkul", "film", "osszeomlas", "lefagyas", "mas_hang", "vege", "kilepes")

    def fut(self, reszek):
        for r in reszek:
            print("== " + r, flush=True)
            elozo = sum(1 for s in self.sorok if s[2] and not s[1])
            try:
                # ha egy korábbi rész magával vitte a programot, a többi attól még kiderülhet
                if r not in ("konyvtar_nelkul", "film") and not (self.h and self.h.is_alive() and self.gep.pid()) and not self.nyit():
                    continue
                getattr(self, "resz_" + r)()
            except Exception as e:   # a szkript hibája se vigye el a többi rész eredményét
                self.allit(r + ": a próba hibázott", False, f"{type(e).__name__}: {e}")
            if sum(1 for s in self.sorok if s[2] and not s[1]) > elozo:   # bukott: kép és visszakövetés, hogy egy futásból kiderüljön az ok
                self.kep_hibanal(r + "-hiba")
                for nev, pid in (("video", self.gep.pid(VIDEO)), ("aqulify", self.gep.pid())):
                    self.gep.visszakovetes(os.path.join(self.ki, f"{r}-hiba-{nev}.txt"), pid)
                self.alszik(3)
            if self.h and self.h.video():
                with open(os.path.join(self.ki, "allapot-" + r + ".json"), "w", encoding="utf-8") as f:
                    json.dump({k: self.h.last.get(k) for k in ("video_state", "queue_result", "status")}, f, ensure_ascii=False, indent=1)
        rossz = [s for s in self.sorok if s[2] and not s[1]]
        with open(os.path.join(self.ki, "eredmeny.md"), "w", encoding="utf-8") as f:
            f.write("| Állítás | Eredmény | Részlet |\n| --- | --- | --- |\n")
            for nev, ok, kot, resz in self.sorok:
                f.write(f"| {nev} | {'jó' if ok else '**HIBA**' if kot else 'figyelmeztetés'} | {resz.replace('|', '/')} |\n")
        print(f"{len(self.sorok)} állítás, {len(rossz)} hiba", flush=True)
        return 1 if rossz or not self.sorok else 0


def main():
    port, ki = int(sys.argv[1]), os.path.abspath(sys.argv[2])
    os.makedirs(ki, exist_ok=True)
    reszek = sys.argv[4].split(",") if len(sys.argv) > 4 and sys.argv[3] == "--csak" else Proba.RESZEK
    munka = os.environ.get("RUNNER_TEMP", "/tmp")
    zene, minta = os.path.join(munka, "zene.wav"), os.path.join(munka, "minta.mkv")
    if not os.path.exists(zene):   # halk 440 Hz, 30 s
        with wave.open(zene, "wb") as w:
            w.setnchannels(2), w.setsampwidth(2), w.setframerate(48000)
            w.writeframes(b"".join(struct.pack("<hh", *(2 * [int(1600 * math.sin(2 * math.pi * 440 * i / 48000))])) for i in range(48000 * 30)))
    if not os.path.exists(minta) and reszek == ["konyvtar_nelkul"]:   # könyvtár nélkül úgysem nyílik meg
        with open(minta, "wb") as f:
            f.write(b"x")
    p = Proba(port, ki, Gep(), minta, os.path.join(munka, "rovid.mkv"), zene)
    sys.exit(p.fut(reszek))


if __name__ == "__main__":
    main()
