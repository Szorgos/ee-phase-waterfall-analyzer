#!/usr/bin/env python3
"""Élő próba: a motor streamer-célja (include/streamer_bridge.hpp) egy ál-rendererrel (fake_renderer.py), a felület
útján (WebSocket: discover_streamers, streamer_select, queue_play, media, set_volume -> streamer_target).

Hang nem szól: a motor a saját, elszigetelt PipeWire-környezetében null sinkekre dolgozik (multiout_live.sh), az
ál-renderer pedig csak letölti a fájlt (SHA-256-ot számol) és időben eljátssza a lejátszást.

Hibamódok, mindegyik külön ál-rendererrel: alap (SetNext, események), --no-next, --no-mute, --no-events (SUBSCRIBE 501),
--reject-wav (714), --slow (lassú letöltés), --no-fetch, --error500, --lose-playing (elveszett „PLAYING” esemény),
--vanish-after (eltűnik, új porton tér vissza ugyanazzal az UDN-nel), --takeover-after (másik vezérlő átveszi).

Futtatás: AQ_ENGINE_PORT=<port> tests/live/multiout_live.sh <build> python3 -I tests/live/streamer_target_live.py <build>
(az AQ_PORT és az AQ_WORK változót a multiout_live.sh adja).
"""
import hashlib
import json
import os
import re
import select
import shutil
import subprocess
import sys
import time
import wave
import math

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
from wsclient import WS  # noqa: E402

PORT = int(os.environ.get("AQ_PORT", "0"))
WORK = os.environ.get("AQ_WORK", "")
BUILD = sys.argv[1] if len(sys.argv) > 1 else "build"
FAKE = os.path.join(HERE, "fake_renderer.py")
fails = 0


def check(cond, msg):
    global fails
    print(("  [OK]   " if cond else "  [HIBA] ") + msg, flush=True)
    if not cond:
        fails += 1
    return cond


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


class Engine:
    """WebSocket-kliens: minden beérkező üzenetet feldolgoz, a legutóbbi streamer_target-et megjegyzi."""

    def __init__(self, port):
        self.ws = WS(port)
        self.target = {}
        self.targets = []

    def send(self, obj):
        self.ws.send(obj)

    def _one(self, wait_s):
        if not self.ws.buf:
            r, _, _ = select.select([self.ws.s], [], [], wait_s)
            if not r:
                return None
        op, p = self.ws.recv()   # a keret közepén nem szakad meg (a socket időkorlátja 5 s)
        if op != 1:
            return None
        try:
            m = json.loads(p)
        except ValueError:
            return None
        if m.get("type") == "streamer_target":
            self.target = m
            self.targets.append((time.monotonic(), m))
        return m

    def wait(self, pred, timeout):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            m = self._one(min(0.3, max(0.01, end - time.monotonic())))
            if m is not None and pred(m):
                return m
        return None

    def wait_target(self, pred, timeout):
        if self.target and pred(self.target):
            return self.target
        return self.wait(lambda m: m.get("type") == "streamer_target" and pred(m), timeout)

    def request(self, obj, reply_type, timeout=10):
        self.send(obj)
        return self.wait(lambda m: m.get("type") == reply_type, timeout)

    def drain(self, seconds):
        self.wait(lambda m: False, seconds)


class Fake:
    def __init__(self, name, *flags, track_sec=3.0):
        self.name = "AqTeszt " + name
        self.log = os.path.join(WORK, f"fake-{name}.jsonl")
        self.p = subprocess.Popen([sys.executable, "-I", FAKE, "--log", self.log, "--name", self.name, "--track-sec",
                                   str(track_sec), *flags], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        line = self.p.stdout.readline().split()
        if not line or line[0] != "READY":
            print(self.p.stderr.read())
            raise SystemExit("az ál-renderer nem indult")
        self.ip, self.port, self.udn = line[1], int(line[2]), line[3]

    def events(self, ev=None, name=None):
        out = []
        try:
            with open(self.log, encoding="utf-8") as f:
                for l in f:
                    e = json.loads(l)
                    if (ev is None or e.get("ev") == ev) and (name is None or e.get("name") == name):
                        out.append(e)
        except FileNotFoundError:
            pass
        return out

    def wait_event(self, pred, timeout):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            for e in self.events():
                if pred(e):
                    return e
            time.sleep(0.1)
        return None

    def stop(self):
        self.p.terminate()
        try:
            self.p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.p.kill()


def dump(eng, fake):
    """Hibánál: az ál-renderer naplója és a streamer_target-ek (a hiba helyének megtalálásához)."""
    eng.drain(0.5)   # a közben beérkezett üzenetek
    t_start = fake.events()[0]["t"] if fake.events() else 0
    print("    --- ál-renderer napló ---")
    for e in fake.events():
        if e.get("ev") not in ("notify",):
            e = dict(e)
            e["t"] = round(e["t"] - t_start, 2)
            print("    " + json.dumps(e, ensure_ascii=False)[:220])
    print("    --- streamer_target (utolsó 15) ---")
    for _, t in eng.targets[-15:]:
        print("    " + json.dumps({k: t.get(k) for k in ("status", "error", "posSec", "durSec", "gapless")}))


def own_engine(eng):
    """A port a saját, most fordított motorunké-e (a hallgató folyamat futtatható fájlja), és van-e state.caps."""
    st = eng.request({"type": "hello", "client": "streamer_target_live"}, "state")
    out = subprocess.run(["ss", "-ltnpH", f"sport = :{PORT}"], capture_output=True, text=True).stdout
    pids = set(re.findall(r"pid=(\d+)", out))
    exe = ""
    for pid in pids:
        try:
            exe = os.path.realpath(f"/proc/{pid}/exe")
        except OSError:
            pass
    want = os.path.realpath(os.path.join(BUILD, "aqulify-engine"))
    check(st is not None and "caps" in st, "a motor válaszol, a state-ben van caps")
    check(exe == want, f"a {PORT} porton a saját motorunk fut (PID {','.join(sorted(pids)) or '?'}, {exe})")


def make_music():
    d = os.path.join(WORK, "music")
    os.makedirs(d, exist_ok=True)
    shutil.copyfile(os.path.join(ROOT, "tests", "data", "player_stereo44.flac"), os.path.join(d, "x.flac"))
    # három különböző tartalmú WAV (más frekvencia): a letöltés SHA-256-ja így megmondja, melyik szám ment át
    for n, f in (("a", 440), ("b", 550), ("c", 660)):
        with wave.open(os.path.join(d, f"{n}.wav"), "wb") as w:   # 3 s, halk szinusz (lejátszani úgysem fogjuk)
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(44100)
            frames = bytearray()
            for i in range(44100 * 3):
                v = int(800 * math.sin(2 * math.pi * f * i / 44100))
                frames += v.to_bytes(2, "little", signed=True) * 2
            w.writeframes(bytes(frames))
    return d


def library_ids(eng, music):
    eng.request({"type": "library_set_roots", "roots": [music]}, "library")
    info = None
    for _ in range(60):
        info = eng.request({"type": "library_info"}, "library")
        if info and not info.get("scanning") and info.get("tracks", 0) >= 4:
            break
        time.sleep(0.5)
    ids = {}
    albums = eng.request({"type": "library_albums", "offset": 0, "limit": 100}, "library_albums") or {}
    for a in albums.get("items", []):
        al = eng.request({"type": "library_album", "id": a["id"]}, "library_album") or {}
        for t in al.get("tracks", []):
            ids[t["file"]] = t["id"]
    check(all(k in ids for k in ("x.flac", "a.wav", "b.wav", "c.wav")), f"a zenetár beolvasta a próbafájlokat ({sorted(ids)})")
    return ids


def discover(eng, fake, need_sink=False, tries=4):
    for _ in range(tries):
        m = eng.request({"type": "discover_streamers", "timeoutMs": 3500}, "streamers", timeout=20)
        dev = next((d for d in (m or {}).get("devices", []) if d.get("name") == fake.name), None)
        if dev and (not need_sink or any("sink" in p for p in dev.get("protocols", []))):
            return dev
        time.sleep(1.0)
    return None


def select_dev(eng, dev):
    t0 = time.monotonic()
    eng.send({"type": "streamer_select", "id": dev["id"], "mode": "file"})
    first = eng.wait_target(lambda t: t.get("id") == dev["id"], 5)
    dt = time.monotonic() - t0
    done = eng.wait_target(lambda t: t.get("id") == dev["id"] and t.get("status") in ("idle", "error", "taken", "stopped"), 20)
    return first, dt, done


def deselect(eng):
    eng.send({"type": "streamer_select", "id": "", "mode": ""})
    return eng.wait_target(lambda t: t.get("id") == "", 10)


def queue_index(eng):
    q = eng.request({"type": "queue_get"}, "queue")
    return q.get("index", -99) if q else -99


def fetched(fake, digest, timeout, after_t=0.0):
    return fake.wait_event(lambda e: e.get("ev") == "fetch" and e.get("sha256") == digest and e.get("t", 0) >= after_t, timeout)


def setup_mode(eng, title, fake):
    print(f"\n== {title} ({fake.ip}:{fake.port})", flush=True)
    dev = discover(eng, fake)
    if not check(dev is not None, "a felderítés megtalálta"):
        return None
    first, dt, done = select_dev(eng, dev)
    check(done is not None and done.get("status") == "idle", f"kiválasztva: idle ({(done or {}).get('status')})")
    return dev


# ---------------------------------------------------------------- módok

def mode_basic(eng, ids, files):
    fake = Fake("alap", track_sec=3.0)
    try:
        print(f"\n== alap: SetNext, események, hangerő, szünet ({fake.ip}:{fake.port})", flush=True)
        dev = discover(eng, fake)
        if not check(dev is not None, "a felderítés megtalálta"):
            return
        first, dt, done = select_dev(eng, dev)
        check(first is not None and dt < 1.0, f"a kiválasztás azonnal visszajelez ({dt * 1000:.0f} ms, {(first or {}).get('status')})")
        check(done is not None and done.get("status") == "idle", f"utána: idle ({(done or {}).get('status')})")
        dev2 = discover(eng, fake, need_sink=True)
        check(dev2 is not None, "a következő felderítésben a renderer formátumai (sink) is ott vannak")
        g = eng.wait_target(lambda t: t.get("gapless") is True, 8)
        check(g is not None, "a képességek beérkeztek: gapless = true")
        check(bool(fake.events("subscribe")), "feliratkozott az eseményekre (GENA)")
        t0 = time.time()
        eng.request({"type": "queue_play", "source": "tracks", "ids": [ids["a.wav"], ids["b.wav"]]}, "queue")
        p = eng.wait_target(lambda t: t.get("status") == "playing", 10)
        check(p is not None, "a sor első tétele a streameren szól (playing)")
        fa = fetched(fake, files["a.wav"], 10, t0)
        check(fa is not None, "az ál-renderer letöltötte az a.wav-ot: SHA-256 egyezik")
        check(fa is not None and "a.wav" not in fa["uri"], "a cím nem tartalmazza a fájlnevet")
        nx = fake.wait_event(lambda e: e.get("ev") == "action" and e.get("name") == "SetNextAVTransportURI", 8)
        check(nx is not None, "SetNextAVTransportURI elküldve")
        fb = fetched(fake, files["b.wav"], 15, t0)
        check(fb is not None, "a következő szám (b.wav) letöltve: SHA-256 egyezik")
        adv = fake.wait_event(lambda e: e.get("ev") == "advance", 10)
        check(adv is not None, "szünetmentes továbblépés a streameren")
        ok = False
        for _ in range(30):
            if queue_index(eng) == 1:
                ok = True
                break
            time.sleep(0.3)
        check(ok, "a sor indexe követi: 1")
        # hangerő
        eng.send({"type": "set_volume", "level": 0.3})
        sv = fake.wait_event(lambda e: e.get("name") == "SetVolume" and e.get("args", {}).get("DesiredVolume") == "30", 5)
        check(sv is not None, "set_volume 0,3 -> SetVolume 30 a streameren")
        v = eng.wait_target(lambda t: abs(t.get("volume", -1) - 0.30) < 0.011, 5)
        check(v is not None, "streamer_target.volume = 0,30")
        # némítás: a "muted" a streamer nyugtája után változik
        check(eng.target.get("muted") is False, "streamer_target.muted = false (a streamertől olvasva)")
        eng.send({"type": "set_volume", "muted": True})
        mu = fake.wait_event(lambda e: e.get("name") == "SetMute" and e.get("args", {}).get("DesiredMute") == "1", 5)
        check(mu is not None and eng.wait_target(lambda t: t.get("muted") is True, 5) is not None,
              "set_volume muted -> SetMute 1, streamer_target.muted = true")
        eng.send({"type": "set_volume", "muted": False})
        check(eng.wait_target(lambda t: t.get("muted") is False, 5) is not None, "némítás ki -> muted = false")
        # szünet és folytatás (a b szám hossza 3 s: új lejátszással)
        eng.request({"type": "queue_play", "source": "tracks", "ids": [ids["c.wav"]]}, "queue")
        eng.wait_target(lambda t: t.get("status") == "playing", 10)
        eng.send({"type": "media", "action": "pause"})
        ps = eng.wait_target(lambda t: t.get("status") == "paused", 5)
        check(ps is not None and fake.events("action", "Pause"), "media pause -> Pause, állapot: paused")
        eng.send({"type": "media", "action": "play"})
        pl = eng.wait_target(lambda t: t.get("status") == "playing", 5)
        check(pl is not None, "media play -> playing")
        d = deselect(eng)
        check(d is not None, "kiválasztás törölve: a cél ismét ez a gép")
    finally:
        fake.stop()


def mode_no_next(eng, ids, files):
    fake = Fake("no-next", "--no-next", track_sec=3.0)
    try:
        if not setup_mode(eng, "nincs SetNext", fake):
            return
        g = eng.wait_target(lambda t: t.get("gapless") is False, 3)
        check(g is not None, "gapless = false")
        t0 = time.time()
        eng.request({"type": "queue_play", "source": "tracks", "ids": [ids["a.wav"], ids["b.wav"]]}, "queue")
        check(eng.wait_target(lambda t: t.get("status") == "playing", 10) is not None, "playing")
        fb = fetched(fake, files["b.wav"], 20, t0)
        if not check(fb is not None, "a szám vége után a motor maga küldi a következőt (b.wav letöltve, SHA-256 egyezik)"):
            dump(eng, fake)
        sets = fake.events("action", "SetAVTransportURI")
        check(len(sets) >= 2 and not fake.events("action", "SetNextAVTransportURI"),
              f"tartalék út: {len(sets)} SetAVTransportURI, SetNext nélkül")
        deselect(eng)
    finally:
        fake.stop()


def mode_no_mute(eng):
    fake = Fake("no-mute", "--no-mute", track_sec=3.0)
    try:
        if not setup_mode(eng, "nincs GetMute / SetMute", fake):
            return
        t = eng.wait_target(lambda t: "volume" in t, 5)
        check(t is not None and "muted" not in t and t.get("fixedVolume") is False,
              "hangerő van, a \"muted\" mező kimarad (ismeretlen)")
        # ez az eszköz az eseményben küld Mute-ot, pedig SetMute-ja nincs: a motor azt nem veheti át
        n = len(eng.targets)
        eng.send({"type": "set_volume", "level": 0.25})
        eng.drain(2.5)
        late = eng.targets[n:]
        check(bool(late) and late[-1][1].get("volume") == 0.25 and all("muted" not in m for _, m in late),
              "az esemény Mute mezője sem hozza létre a \"muted\"-et")
        deselect(eng)
    finally:
        fake.stop()


def mode_no_events(eng, ids, files):
    fake = Fake("no-events", "--no-events", track_sec=3.0)
    try:
        if not setup_mode(eng, "nincsenek események (SUBSCRIBE 501)", fake):
            return
        check(bool(fake.events("subscribe_refused")), "a SUBSCRIBE-ot elutasította")
        t0 = time.time()
        eng.request({"type": "queue_play", "source": "tracks", "ids": [ids["a.wav"], ids["b.wav"]]}, "queue")
        check(eng.wait_target(lambda t: t.get("status") == "playing", 10) is not None, "lekérdezéssel is: playing")
        fb = fetched(fake, files["b.wav"], 20, t0)
        check(fb is not None, "továbblépés lekérdezéssel (b.wav letöltve)")
        ok = False
        for _ in range(40):
            if queue_index(eng) == 1:
                ok = True
                break
            time.sleep(0.3)
        check(ok, "a sor indexe: 1")
        deselect(eng)
    finally:
        fake.stop()


def mode_reject_wav(eng, ids, files):
    fake = Fake("reject-wav", "--reject-wav", track_sec=3.0)
    try:
        if not setup_mode(eng, "714 a WAV-ra", fake):
            return
        t0 = time.time()
        eng.request({"type": "queue_play", "source": "tracks", "ids": [ids["a.wav"], ids["x.flac"]]}, "queue")
        fa = fetched(fake, files["x.flac"], 15, t0)
        check(fa is not None, "a nem fogadott WAV-ot átugorta, az x.flac szól (SHA-256 egyezik)")
        check(not fake.events("fetch") or all(not e["uri"].endswith(".wav") for e in fake.events("fetch")), "a WAV-ot nem töltötte le")
        ok = False
        for _ in range(20):
            if queue_index(eng) == 1:
                ok = True
                break
            time.sleep(0.3)
        check(ok, "a sor indexe: 1")
        sk = eng.wait_target(lambda t: t.get("skipped"), 5)
        s = (sk or {}).get("skipped", {})
        check(s.get("seq", 0) >= 1 and s.get("count") == 1 and s.get("reason") == "format" and s.get("title") == "a",
              f"skipped: az átugrott szám címe és oka ({s})")
        # egyedül a nem fogadott szám: nincs mire ugrani, ezért hiba, nem átugrás
        eng.request({"type": "queue_play", "source": "tracks", "ids": [ids["b.wav"]]}, "queue")
        e = eng.wait_target(lambda t: t.get("status") == "error", 10) or {}
        check(e.get("error") == "format" and e.get("skipped", {}).get("seq") == s.get("seq"),
              f"egyetlen nem fogadott szám: error / format, új átugrás nélkül ({e.get('error')} {e.get('skipped')})")
        # az előző szám (x.flac) még szólhatott a streameren: ez nem írhatja felül a hibát
        eng.drain(2.5)
        check(eng.target.get("status") == "error" and eng.target.get("error") == "format",
              f"2,5 s múlva is error / format ({eng.target.get('status')} {eng.target.get('error', '')})")
        deselect(eng)
    finally:
        fake.stop()


def mode_slow(eng, ids, files, music):
    size = os.path.getsize(os.path.join(music, "x.flac"))
    bps = max(4096, size // 6)
    fake = Fake("slow", "--slow", str(bps), track_sec=30.0)
    try:
        if not setup_mode(eng, f"lassú letöltés ({bps} B/s, ~6 s)", fake):
            return
        t0, n = time.time(), len(eng.targets)   # csak az innentől érkező állapotok számítanak (az előző próba hibái nem)
        eng.request({"type": "queue_play", "source": "tracks", "ids": [ids["x.flac"]]}, "queue")
        check(eng.wait_target(lambda t: t.get("status") == "playing", 10) is not None, "playing")
        fa = fetched(fake, files["x.flac"], 40, t0)
        check(fa is not None and fa.get("ms", 0) >= 3000, f"a lassú letöltés is teljes, SHA-256 egyezik ({(fa or {}).get('ms')} ms)")
        eng.drain(1.0)
        check(not any(t.get("error") for _, t in eng.targets[n:] if t.get("id")) and eng.target.get("status") == "playing",
              f"közben nincs hiba ({eng.target.get('status')})")
        deselect(eng)
    finally:
        fake.stop()


def mode_no_fetch(eng, ids):
    fake = Fake("no-fetch", "--no-fetch", track_sec=60.0)
    try:
        if not setup_mode(eng, "a Play után nem tölt le", fake):
            return
        eng.request({"type": "queue_play", "source": "tracks", "ids": [ids["x.flac"]]}, "queue")
        e = eng.wait_target(lambda t: t.get("error") == "no_fetch", 25)
        check(e is not None and e.get("status") == "error", f"hiba: no_fetch ({(e or {}).get('status')})")
        # az ál-renderer közben is PLAYING-et mond: a hiba nem íródhat felül
        n = len(eng.targets)
        eng.drain(4.0)
        check(all(m.get("error") == "no_fetch" for _, m in eng.targets[n:]) and eng.target.get("error") == "no_fetch",
              f"4 s múlva is no_fetch ({eng.target.get('status')} {eng.target.get('error', '')})")
        deselect(eng)
    finally:
        fake.stop()


def mode_error500(eng, ids):
    fake = Fake("error500", "--error500", track_sec=3.0)
    try:
        dev = setup_mode(eng, "HTTP 500 a SetAVTransportURI-ra", fake)
        if not dev:
            return
        eng.request({"type": "queue_play", "source": "tracks", "ids": [ids["x.flac"]]}, "queue")
        e = eng.wait_target(lambda t: t.get("status") == "error", 10)
        check(e is not None and e.get("error") == "renderer", f"hiba: renderer ({(e or {}).get('error')})")
        check(not fake.events("action", "Play"), "Play nem ment ki")
        # ugyanaz a streamer újra: új próba a betöltött számmal; nem ragad "connecting"-ben
        n = len(fake.events("action", "SetAVTransportURI"))
        eng.send({"type": "streamer_select", "id": dev["id"], "mode": "file"})
        ok, end = False, time.monotonic() + 15
        while not ok and time.monotonic() < end:
            eng.drain(0.3)
            ok = len(fake.events("action", "SetAVTransportURI")) > n and eng.target.get("status") == "error"
        check(ok and eng.target.get("error") == "renderer",
              f"újraválasztva: újra elküldi a számot, és ismét a hibát jelzi ({eng.target.get('status')} {eng.target.get('error', '')})")
        deselect(eng)
    finally:
        fake.stop()


def mode_lose_playing(eng, ids):
    fake = Fake("lose-playing", "--lose-playing", track_sec=60.0)
    try:
        if not setup_mode(eng, "a „PLAYING” esemény elvész", fake):
            return
        eng.request({"type": "queue_play", "source": "tracks", "ids": [ids["x.flac"]]}, "queue")
        check(fake.wait_event(lambda e: e.get("ev") == "silent_playing", 10) is not None, "a renderer esemény nélkül kezd szólni")
        check(eng.wait_target(lambda t: t.get("status") == "playing", 10) is not None,
              f"a motor lekérdezéssel észreveszi: playing ({eng.target.get('status')})")
        deselect(eng)
    finally:
        fake.stop()


def mode_vanish(eng, ids, files):
    fake = Fake("vanish", "--vanish-after", "2", "--vanish-for", "6", track_sec=60.0)
    try:
        dev = setup_mode(eng, "eltűnik, majd új porton tér vissza", fake)
        if not dev:
            return
        t0 = time.time()
        eng.request({"type": "queue_play", "source": "tracks", "ids": [ids["x.flac"]]}, "queue")
        check(eng.wait_target(lambda t: t.get("status") == "playing", 10) is not None, "playing")
        off = fake.wait_event(lambda e: e.get("ev") == "offline", 10)
        check(off is not None, "az ál-renderer eltűnt")
        c = eng.wait_target(lambda t: t.get("status") == "connecting", 15)
        check(c is not None, "a motor észrevette: connecting (újrapróba)")
        on = fake.wait_event(lambda e: e.get("ev") == "online" and e.get("port") != fake.port, 15)
        check(on is not None, f"visszatért új porton ({(on or {}).get('port')})")
        back = eng.wait_target(lambda t: t.get("status") == "playing", 40)
        check(back is not None and back.get("id") == dev["id"], f"az UDN-keresés megtalálta: újra playing ({(back or {}).get('status')})")
        t_on = (on or {}).get("t", 0)
        res = fake.wait_event(lambda e: e.get("ev") == "action" and e.get("name") == "SetAVTransportURI" and e["t"] >= t_on, 5)
        check(res is not None and fetched(fake, files["x.flac"], 10, t_on) is not None,
              "a sor tétele újra a streameren (az újraindult eszközre újra elküldve, letöltve)")
        deselect(eng)
    finally:
        fake.stop()


def mode_takeover(eng, ids):
    fake = Fake("takeover", "--takeover-after", "2", track_sec=60.0)
    try:
        if not setup_mode(eng, "másik vezérlő átveszi", fake):
            return
        eng.request({"type": "queue_play", "source": "tracks", "ids": [ids["x.flac"]]}, "queue")
        check(eng.wait_target(lambda t: t.get("status") == "playing", 10) is not None, "playing")
        tk = eng.wait_target(lambda t: t.get("status") == "taken", 15)
        check(tk is not None, "állapot: taken")
        n = len(fake.events("action", "SetAVTransportURI"))
        eng.drain(4.0)
        check(len(fake.events("action", "SetAVTransportURI")) == n and eng.target.get("status") == "taken",
              "4 s alatt nem küldött újra semmit (nem harcol)")
        eng.send({"type": "media", "action": "play"})
        pl = eng.wait_target(lambda t: t.get("status") == "playing", 10)
        check(pl is not None and len(fake.events("action", "SetAVTransportURI")) > n, "a lejátszás gomb visszaveszi")
        deselect(eng)
    finally:
        fake.stop()


def main():
    if not PORT or not WORK:
        raise SystemExit("AQ_PORT / AQ_WORK hiányzik (multiout_live.sh-val futtasd)")
    music = make_music()
    files = {n: sha(os.path.join(music, n)) for n in os.listdir(music)}
    eng = Engine(PORT)
    own_engine(eng)
    ids = library_ids(eng, music)
    if fails:
        sys.exit(1)
    only = os.environ.get("AQ_ST_ONLY", "")
    modes = [
        ("alap", lambda: mode_basic(eng, ids, files)),
        ("no-next", lambda: mode_no_next(eng, ids, files)),
        ("no-mute", lambda: mode_no_mute(eng)),
        ("no-events", lambda: mode_no_events(eng, ids, files)),
        ("reject-wav", lambda: mode_reject_wav(eng, ids, files)),
        ("slow", lambda: mode_slow(eng, ids, files, music)),
        ("no-fetch", lambda: mode_no_fetch(eng, ids)),
        ("error500", lambda: mode_error500(eng, ids)),
        ("lose-playing", lambda: mode_lose_playing(eng, ids)),
        ("vanish", lambda: mode_vanish(eng, ids, files)),
        ("takeover", lambda: mode_takeover(eng, ids)),
    ]
    for name, fn in modes:
        if not only or name in only.split(","):
            fn()
    own_engine(eng)
    print("\nAZ ÉLŐ PRÓBA SIKERES" if fails == 0 else f"\n{fails} HIBA")
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
