#!/usr/bin/env python3
"""
A dalszöveg (status.media.lyrics, get_media_lyrics) élő tesztje valódi motorral.
Indítás: AQ_ENGINE_PORT=<saját port> tests/live/multiout_live.sh <build> python3 -I tests/live/lyrics_live.py

Ellenőrzi: a zenetárból indított szám szövege megjön; ismeretlen azonosítóra és szöveg nélküli számnál nincs szöveg;
tekerés után a hely a jó sorra mutat; és megosztott módban a kiírt hely és a hangkártyán megszólaló hang eltérése
(ebből számol a szöveg időzítése): legfeljebb MAX_LAG_MS, rövid és hosszú DSP-lánccal is.
Minden szöveg kitalált.
"""
import array, json, math, os, statistics, struct, subprocess, sys, threading, time, wave

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS, aq_port  # noqa: E402

PORT = aq_port()
WORK = os.environ.get("AQ_WORK", "/tmp")
SR = 48000
BEEPS = (2.0, 4.0, 6.0, 8.0)
MAX_LAG_MS = 100
fails = 0


def check(ok, text):
    global fails
    print(("  [OK]   " if ok else "  [HIBA] ") + text, flush=True)
    if not ok:
        fails += 1


def make_wav(path, seconds, beeps=()):
    buf = array.array("h", bytes(4 * int(SR * seconds)))
    for t in beeps:
        a = int(t * SR)
        for i in range(SR // 5):
            v = int(12000 * math.sin(2 * math.pi * 1000 * i / SR))
            buf[2 * (a + i)] = v
            buf[2 * (a + i) + 1] = v
    with wave.open(path, "wb") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
        w.writeframes(buf.tobytes())


class Client:
    """Kapcsolat, amely a háttérben olvas: a legutóbbi állapot (az érkezés idejével) és a többi üzenet."""

    def __init__(self):
        self.ws = WS(PORT)
        self.media, self.path, self.at, self.msgs, self.lock = {}, {}, 0.0, [], threading.Lock()
        self.ws.send({"type": "hello", "client": "lyrics_live"})
        self.ws.send({"type": "subscribe", "spectrum": 0})
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        self.ws.s.settimeout(None)
        while True:
            try:
                op, p = self.ws.recv()
            except (EOFError, OSError):
                return
            if op != 1:
                continue
            m = json.loads(p.decode("utf-8"))   # hibás UTF-8 itt kivételt dob
            with self.lock:
                if m.get("type") == "status":
                    self.media, self.path, self.at = m.get("media") or {}, m.get("path") or {}, time.monotonic()
                else:
                    self.msgs.append(m)

    def send(self, **m):
        self.ws.send(m)

    def wait(self, cond, seconds=8.0):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            with self.lock:
                if cond(self.media):
                    return dict(self.media)
            time.sleep(0.02)
        return None

    def ask(self, want, **m):
        with self.lock:
            self.msgs = [x for x in self.msgs if x.get("type") != want]
        self.send(**m)
        end = time.monotonic() + 8
        while time.monotonic() < end:
            with self.lock:
                for x in self.msgs:
                    if x.get("type") == want:
                        return x
            time.sleep(0.02)
        return {}


def line_at(lines, pos):
    cur = None
    for ln in lines:
        if ln["t"] <= pos:
            cur = ln["text"]
    return cur


music = os.path.join(WORK, "zene")
os.makedirs(music)
make_wav(os.path.join(music, "Őszi szám.wav"), 11, BEEPS)
make_wav(os.path.join(music, "Szöveg nélkül.wav"), 5)
with open(os.path.join(music, "Őszi szám.lrc"), "wb") as f:       # Windows-1250, ahogy a régi programok írták
    f.write("[offset:+100]\r\n[00:01.10]Első sor\r\n[00:03.10]Őszi tűz\r\n[00:05.10]\r\n[00:07.10]Utolsó sor".encode("cp1250"))

c = Client()
c.send(type="library_set_roots", roots=[music])
tracks = {}
for _ in range(60):
    time.sleep(0.25)
    root = c.ask("library_folder", type="library_folder", id="")
    for fo in root.get("folders", []):
        got = c.ask("library_folder", type="library_folder", id=fo["id"])
        tracks.update({t["title"]: t["id"] for t in got.get("tracks", [])})
    tracks.update({t["title"]: t["id"] for t in root.get("tracks", [])})
    if len(tracks) >= 2:
        break
check(len(tracks) == 2, f"zenetár: {sorted(tracks)}")

print("[1] Szöveg a zenetárból indított számhoz")
c.send(type="queue_play", source="tracks", ids=[tracks.get("Őszi szám", ""), tracks.get("Szöveg nélkül", "")])
m = c.wait(lambda x: x.get("playing") and x.get("lyrics")) or {}
check(bool(m.get("lyrics")), f"status.media.lyrics = {m.get('lyrics')!r}")
check(music not in json.dumps(m, ensure_ascii=False), "az útvonal nem kerül ki a státuszba")
ly = c.ask("media_lyrics", type="get_media_lyrics", id=m.get("lyrics", ""))
lines = ly.get("lines", [])
check(ly.get("id") == m.get("lyrics") and ly.get("source") == "lrc" and ly.get("synced") is True and
      [(x["t"], x["text"]) for x in lines] == [(1.0, "Első sor"), (3.0, "Őszi tűz"), (5.0, ""), (7.0, "Utolsó sor")],
      f"media_lyrics: {json.dumps(ly, ensure_ascii=False)}")
bad = c.ask("media_lyrics", type="get_media_lyrics", id="../../etc/passwd")
check(bad.get("id") == "../../etc/passwd" and "lines" not in bad, f"ismeretlen azonosító: {bad}")
c.send(type="get_media_lyrics", id=5)
c.send(type="get_media_lyrics", id="x" * 5000)
check(c.ask("pong", type="ping").get("type") == "pong", "hibás kérések után a motor válaszol")

print("[2] Tekerés előre és hátra")
for target, want in ((7.5, "Utolsó sor"), (3.4, "Őszi tűz"), (0.2, None)):
    c.send(type="media", action="seek", position=target)
    time.sleep(0.7)
    with c.lock:
        pos = c.media.get("position", -1) + (time.monotonic() - c.at)
    check(target <= pos < target + 1.6 and line_at(lines, pos) == want, f"{target} s-ra tekerve: hely {pos:.2f} s, a sor: {line_at(lines, pos)!r}")

print("[3] Szöveg nélküli szám")
c.send(type="media", action="next")
m = c.wait(lambda x: x.get("title") == "Szöveg nélkül") or {}
time.sleep(1.2)
with c.lock:
    m = dict(c.media)
check(m.get("title") == "Szöveg nélkül" and "lyrics" not in m, f"nincs lyrics mező: {m}")
c.send(type="player_stop")


def measure(label):
    """A sípszó megszólalása a hangkártyán a státuszból számolt helyhez képest (ms, pozitív: a hang később jön)."""
    c.send(type="player_stop")
    time.sleep(0.8)
    rec = subprocess.Popen(["parec", "--device=dac_a.monitor", "--format=s16le", "--rate=48000", "--channels=2", "--latency-msec=10"],
                           stdout=subprocess.PIPE)
    onsets, stop = [], threading.Event()

    def listen():
        quiet = 1.0
        while not stop.is_set():
            b = rec.stdout.read(4 * 480)          # 10 ms
            if len(b) < 4 * 480:
                return
            now = time.monotonic()
            loud = max(abs(v) for v in array.array("h", b)) > 1500
            if loud and quiet > 0.3:
                onsets.append(now)
            quiet = 0.0 if loud else quiet + 0.01

    th = threading.Thread(target=listen, daemon=True)
    th.start()
    time.sleep(0.5)
    c.send(type="player_open", path=os.path.join(music, "Őszi szám.wav"))
    c.wait(lambda x: x.get("playing") and x.get("position", 0) > 0)
    seen = []                                     # a hely nullpontja a falióra szerint, minden státuszból
    end = time.monotonic() + BEEPS[-1] + 1.5
    last = 0.0
    while time.monotonic() < end:
        with c.lock:
            if c.at != last and c.media.get("playing"):
                last = c.at
                seen.append(c.at - c.media["position"])
            path = dict(c.path)
        time.sleep(0.01)
    stop.set(); rec.kill()
    if len(onsets) < len(BEEPS) or len(seen) < 5:
        check(False, f"{label}: a mérés nem sikerült ({len(onsets)} hang, {len(seen)} állapot)")
        return
    zero = statistics.median(seen)
    lags = [1000 * (o - (zero + t)) for o, t in zip(onsets, BEEPS)]
    lag = statistics.median(lags)
    print(f"  mérés: {label}: a hang {lag:.0f} ms-mal a kiírt hely után ({', '.join(f'{x:.0f}' for x in lags)}); "
          f"dspMs {path.get('dspMs')}, totalMs {path.get('totalMs')}, quantum {path.get('quantum')}, "
          f"a státuszok szórása {1000 * (max(seen) - min(seen)):.0f} ms", flush=True)
    check(abs(lag) <= MAX_LAG_MS, f"{label}: az eltérés legfeljebb {MAX_LAG_MS} ms")


print("[4] A kiírt hely és a hallott hang megosztott módban")
measure("alapbeállítás, DSP nélkül")
c.send(type="set_module_eq", val=1)
c.send(type="set_eq", bands=[{"type": 1, "mode": 0, "freq": 60, "gain": 6, "q": 1.0}], preamp=-6)
measure("EQ, alap mód")
c.send(type="set_live_cap_mode", mode="long")
c.send(type="set_eq_mode", val=1)
c.send(type="set_quality_tier", tier="best")
time.sleep(1.5)
measure("EQ lineáris fázissal, legjobb minőség, hosszú korlát")
c.send(type="set_eq_mode", val=2)
time.sleep(1.5)
measure("EQ FFT módban")
# Hosszú, lineáris fázisú szűrő: a hang az impulzusválasz fő csúcsának idejével (itt 0,8 s) később szól
n = int(0.8 * SR)
c.ws.send_binary(b"AEIR" + struct.pack("<5I", 1, SR, 1, n + 256, 1) + b"k" + bytes(4 * n) + struct.pack("<f", 1.0) + bytes(4 * 255))
c.send(type="set_convolver", autogain=0, dry=-100, wet=0)
c.send(type="set_module_convolver", val=1)
time.sleep(1.5)
measure("konvolver, 0,8 s-os szűrő")
c.send(type="player_stop")

print("MINDEN OK" if fails == 0 else f"{fails} HIBA")
sys.exit(1 if fails else 0)
