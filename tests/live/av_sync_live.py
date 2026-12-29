#!/usr/bin/env python3
"""
Kép és hang szinkronja: a kliensnek jelentett késés = a valódi késés, valódi PipeWire-gráfon. A multiout_live.sh
keretében fut:
  tests/live/multiout_live.sh build python3 -I tests/live/av_sync_live.py

A videólejátszó és a böngésző a rendszertől kérdezi le, mikor szólal meg az éppen átadott hang, és a képet ahhoz
igazítja. A próba ugyanezt teszi: a libpulse-on át rövid hangjeleket játszik az Aqulify eszközre, minden jelhez
kiszámolja a rendszer szerinti megszólalás idejét (pa_simple_get_latency), közben a DAC A monitorán méri a valódit. A
kettő különbsége az, amennyit a kép elcsúszna. A mérés saját hibáját a közvetlenül a DAC A-ra játszott jel adja, azt
levonjuk.

A jelek egyenetlen közökkel jönnek, így egy másodpercnél hosszabb késésnél is egyértelmű, melyik felvett jel melyik
lejátszotthoz tartozik.
"""
import array, ctypes, json, math, os, statistics, struct, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS, aq_port, pw_dump  # noqa: E402
import multiout_live as ml        # noqa: E402

PORT = aq_port()
RATE, CHUNK = 48000, 480                 # 10 ms-os darabok
GAPS = (0.62, 0.95, 0.71, 1.13, 0.83)    # a jelek közei másodpercben (körbe)
BURST = 480                              # a jel hossza (10 ms, Hann-ablakos 2 kHz)
MAX_OFF_MS = 40.0                        # a kép és a hang megengedett eltérése

pa = ctypes.CDLL("libpulse-simple.so.0")


class Spec(ctypes.Structure):
    _fields_ = [("format", ctypes.c_int), ("rate", ctypes.c_uint32), ("channels", ctypes.c_uint8)]


class Attr(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint32) for n in ("maxlength", "tlength", "prebuf", "minreq", "fragsize")]


pa.pa_simple_new.restype = ctypes.c_void_p
pa.pa_simple_new.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_char_p,
                             ctypes.POINTER(Spec), ctypes.c_void_p, ctypes.POINTER(Attr), ctypes.POINTER(ctypes.c_int)]
pa.pa_simple_get_latency.restype = ctypes.c_uint64
pa.pa_simple_get_latency.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_int)]
for f in (pa.pa_simple_write, pa.pa_simple_read):
    f.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_int)]
pa.pa_simple_free.argtypes = [ctypes.c_void_p]


class Pulse:
    """Egy libpulse hangfolyam (32 bites lebegőpontos, egycsatornás)."""

    def __init__(self, device, record):
        d = ctypes.c_uint32(-1).value
        piece = CHUNK * 4
        attr = Attr(d, d, d, d, piece) if record else Attr(d, 10 * piece, d, d, d)
        err = ctypes.c_int(0)
        self.h = pa.pa_simple_new(None, b"av_sync_live", 2 if record else 1, device.encode(), b"proba",
                                  ctypes.byref(Spec(5, RATE, 1)), None, ctypes.byref(attr), ctypes.byref(err))
        if not self.h:
            raise RuntimeError(f"a(z) {device} nem nyitható meg (libpulse-hiba {err.value})")

    def latency(self):
        err = ctypes.c_int(0)
        return pa.pa_simple_get_latency(self.h, ctypes.byref(err)) / 1e6

    def write(self, a):
        pa.pa_simple_write(self.h, a.buffer_info()[0], len(a) * 4, None)

    def read(self, a):
        return pa.pa_simple_read(self.h, a.buffer_info()[0], len(a) * 4, None) == 0

    def close(self):
        pa.pa_simple_free(self.h)


class Recorder(threading.Thread):
    """A DAC monitorának felvétele: a jelek közepének ideje (time.monotonic) a peaks listában."""

    def __init__(self, sink="dac_a"):
        super().__init__(daemon=True)
        self.p, self.run_on, self.peaks = Pulse(sink + ".monitor", True), True, []

    def run(self):
        buf, idx, best = array.array("f", [0.0] * CHUNK), 0, None   # best: (csúcs, mintahely)
        base = []   # a 0. minta ideje a legutóbbi leolvasásokból (a medián kiszűri az ütemezés szórását)
        while self.run_on and self.p.read(buf):
            now = time.monotonic()
            idx += CHUNK
            base = (base + [now - self.p.latency() - idx / RATE])[-50:]
            pk = max(max(buf), -min(buf))
            if pk > 0.02 and (best is None or pk > best[0]):
                k = next(i for i, x in enumerate(buf) if abs(x) == pk)
                best = (pk, idx - CHUNK + k)
            if best and idx - best[1] > 0.2 * RATE:
                self.peaks.append(statistics.median(base) + best[1] / RATE)
                best = None
        self.p.close()

    def stop(self):
        self.run_on = False
        self.join(2)


def play(sink, seconds, log):
    """Hangjelek a sink eszközre; log: (a jel közepének a rendszer szerinti megszólalása, a jelentett késés)."""
    p = Pulse(sink, False)
    burst = [0.4 * math.sin(2 * math.pi * 2000 * i / RATE) * math.sin(math.pi * i / BURST) ** 2 for i in range(BURST)]
    at, n, g = int(0.5 * RATE), 0, 0
    while n < seconds * RATE:
        a = array.array("f", [0.0] * CHUNK)
        for i in range(CHUNK):
            if 0 <= n + i - at < BURST:
                a[i] = burst[n + i - at]
        p.write(a)
        n += CHUNK
        lat, now = p.latency(), time.monotonic()
        if n >= at + BURST:
            log.append((now + lat - (n - at - BURST / 2) / RATE, lat))
            at += int(GAPS[g % len(GAPS)] * RATE)
            g += 1
    p.close()


class Silence(threading.Thread):
    """Néma hangfolyam a háttérben: ettől a lánc fut, és a beállítás szóló hang közben vált."""

    def __init__(self, sink="aqulify_sink"):
        super().__init__(daemon=True)
        self.p, self.run_on = Pulse(sink, False), True
        self.start()

    def run(self):
        a = array.array("f", [0.0] * CHUNK)
        while self.run_on:
            self.p.write(a)
        self.p.close()

    def stop(self):
        self.run_on = False
        self.join(3)


def match(told, heard):
    """A megszólalás és a jelentett idő különbségei annál az eltolódásnál, ahol a legtöbb jel egyezik."""
    best = []
    for t0 in told:
        for h0 in heard:
            off = h0 - t0
            hit = [min((h - t for h in heard), key=lambda d: abs(d - off)) for t in told]
            hit = [d for d in hit if abs(d - off) < 0.03]
            if len(hit) > len(best) or (len(hit) == len(best) and best and abs(off) < abs(statistics.median(best))):
                best = hit
    return best


def measure(sink, seconds=7.0, settle=1.5, rec_sink="dac_a"):
    """(a hang ennyi ms-mal később szól, mint ahogy a kliens tudja; a jelentett késés ms-ban; az egyező jelek száma)"""
    rec, log = Recorder(rec_sink), []
    rec.start()
    start = time.monotonic()
    play(sink, seconds, log)
    time.sleep(0.8 + (log[-1][1] if log else 0))   # a hosszú lánc utolsó jelei is kifutnak
    rec.stop()
    log = [x for x in log if x[0] > start + settle]
    d = match([x[0] for x in log], rec.peaks)
    if len(d) < 3:
        return float("nan"), float("nan"), len(d)
    return 1000 * statistics.median(d), 1000 * statistics.median(x[1] for x in log), len(d)


class Engine:
    def __init__(self):
        self.ws = WS(PORT)
        self.ws.send({"type": "hello", "client": "av_sync_live"})
        self.ws.send({"type": "subscribe", "spectrum": 0})

    def send(self, *msgs):
        for m in msgs:
            self.ws.send_binary(m) if isinstance(m, bytes) else self.ws.send(m)

    @staticmethod
    def dsp_ms():
        ws = WS(PORT)
        ws.send({"type": "hello", "client": "av_sync_live_state"})
        ws.send({"type": "subscribe", "spectrum": 0})
        m = ws.wait_type("state", limit=5000) or {}
        for _ in range(20):
            if "path" in m:
                break
            m = ws.wait_type("status", limit=5000) or {}
        ws.s.close()
        return float((m.get("path") or {}).get("dspMs") or 0.0)


EQ_ON = ({"type": "set_live_cap_mode", "mode": "long"}, {"type": "set_module_eq", "val": 1},
         {"type": "set_eq", "bands": [{"type": 1, "mode": 0, "freq": 60, "gain": 6, "q": 1.0}], "preamp": -6})
LIMITER_ON = ({"type": "set_module_limiter", "val": 1},)
SMALL = EQ_ON + LIMITER_ON + ({"type": "set_eq_mode", "val": 0},)
BIG = EQ_ON + ({"type": "set_quality_tier", "tier": "best"}, {"type": "set_eq_mode", "val": 1})
OFF = ({"type": "set_eq_mode", "val": 0}, {"type": "set_module_eq", "val": 0}, {"type": "set_module_limiter", "val": 0})


# Minden modul a leghosszabb (lineáris fázisú) módjában, a mélyvágás a legmélyebb, 10 Hz-es határon
ALL = BIG + ({"type": "set_module_loudness", "val": 1},
             {"type": "set_loudness", "volume": -10.0, "inputGain": 0.0, "outputGain": 0.0, "mode": 7, "hclip": 0},
             {"type": "set_module_mono", "val": 1}, {"type": "set_mono", "subsonic": 10, "amount": 100, "freq": 100, "mode": 1, "subMode": 1},
             {"type": "set_harmonics", "mode": 1, "amount": 50}, {"type": "set_module_harmonics", "val": 1},
             {"type": "set_compressor", "amount": 50}, {"type": "set_module_compressor", "val": 1},
             {"type": "set_module_limiter", "val": 1}, {"type": "set_limiter", "threshold": -1, "lookahead": 20})
CONV_ON = ({"type": "set_convolver", "autogain": 0, "dry": -100, "wet": 0}, {"type": "set_module_convolver", "val": 1})
OFF += tuple({"type": "set_module_" + m, "val": 0} for m in ("loudness", "mono", "convolver", "harmonics", "compressor")) + (
    {"type": "set_mono", "subsonic": 0},)   # a mélyvágás a mono modultól függetlenül él


def ir(seconds):
    """Impulzusválasz, amelynek a fő csúcsa a megadott időnél van (a hosszú lineáris fázisú szűrő ilyen)"""
    n = int(seconds * RATE)
    return b"AEIR" + struct.pack("<5I", 1, RATE, 1, n + 256, 1) + b"k" + b"\0" * (4 * n) + struct.pack("<f", 1.0) + b"\0" * (4 * 255)


XO = {"type": "set_multiout", "enabled": True, "mode": "crossover", "crossovers": [500],
      "outputs": [{"band": -1, "delay": 40}, {"sink": "dac_b", "band": -1}]}


class Film(threading.Thread):
    """Utánzott felület, amelynél film van megnyitva (a hangját a próba saját hangfolyamai adják)."""

    def __init__(self):
        super().__init__(daemon=True)
        with open(os.path.join(os.environ["XDG_CONFIG_HOME"], "aqulify", "bridge.key")) as f:
            self.ws = WS(PORT, "/?key=" + f.read().strip())
        self.state, self.opened = {}, threading.Event()
        path = os.path.join(os.environ.get("AQ_WORK", "/tmp"), "proba.mkv")
        open(path, "wb").close()
        for m in ({"type": "hello", "client": "av_sync_live_film"}, {"type": "subscribe", "spectrum": 0},
                  {"type": "video_host", "ready": True, "mpv": "proba", "decoders": [], "screens": []},
                  {"type": "queue_play", "source": "files", "paths": [path]}):
            self.ws.send(m)
        self.start()
        self.opened.wait(5)

    def run(self):
        try:
            while True:
                op, body = self.ws.recv()
                m = json.loads(body) if op == 1 else {}
                event = lambda **x: self.ws.send({"type": "video_event", "token": m["token"], **x})
                if m.get("type") == "video_state":
                    self.state = m
                elif m.get("type") == "video_open":
                    event(event="loaded", duration=600)
                    event(event="position", position=1, playing=True)
                    self.opened.set()
                elif m.get("type") == "video_cmd" and m["action"] == "stop":
                    event(event="stopped")
        except (EOFError, OSError):
            pass


def nodes():
    return pw_dump()


def node_id(name, objs=None):
    return next((o["id"] for o in objs or nodes() if ((o.get("info") or {}).get("props") or {}).get("node.name") == name), None)


def sink_latency():
    """Az Aqulify eszköz bemenetén jelzett késés (pw-dump: a port Input irányú Latency paramétere): (ütem, ms)"""
    objs = nodes()
    node = node_id("aqulify_sink", objs)
    for o in objs:
        info = o.get("info") or {}
        if info.get("direction") == "input" and (info.get("props") or {}).get("node.id") == node:
            for x in (info.get("params") or {}).get("Latency") or []:
                if x.get("direction") == "Input":
                    return x.get("maxQuantum", 0), x.get("maxNs", 0) / 1e6
    return 0, 0.0


def reports(name, ms):
    """Hirdeti-e a rendszernek a csomópont legalább ekkora késést (bármelyik portján)?"""
    objs = nodes(); node = node_id(name, objs)
    return any(x.get("maxNs", 0) / 1e6 >= ms - 1 for o in objs if ((o.get("info") or {}).get("props") or {}).get("node.id") == node
               for x in ((o.get("info") or {}).get("params") or {}).get("Latency") or [])


def main():
    base, lat0, n = measure("dac_a")
    ml.check(n >= 3 and abs(base) < 60, f"a mérés saját hibája (közvetlenül a DAC A-ra): {base:.1f} ms, jelentett késés {lat0:.0f} ms, {n} jel")
    eng = Engine()

    def expect(name, *msgs, during=(), wait=1.2):
        """msgs: csendben, during: egy másik, futó hangfolyam mellett. A mérő hangfolyam mindig új: a libpulse a már
        futó hangfolyam becsült késését csak másodpercek alatt, túllendüléssel igazítja a változáshoz."""
        eng.send(*msgs)
        time.sleep(wait)
        bg = None
        if during:
            bg = Silence()
            time.sleep(1.5)
            eng.send(*during)
            time.sleep(max(wait, 2.0))
        off, lat, cnt = measure("aqulify_sink")
        off -= base
        q, ms = sink_latency()
        if bg:
            bg.stop()
        ml.check(cnt >= 3 and abs(off) <= MAX_OFF_MS,
                 f"{name}: a hang {off:+.1f} ms-ra a jelentett időtől (a kliensnek jelentett késés {lat:.0f} ms, az eszközön jelzett "
                 f"{q:g} ütem + {ms:.1f} ms, dspMs {eng.dsp_ms():.1f}, {cnt} jel)")
        return q, ms

    print("[1] A lánc csendben átállítva: a következő lejátszás már a helyes késéssel indul")
    expect("kikapcsolt lánc", *OFF)
    expect("kis késésű lánc (EQ alap mód, limiter)", *SMALL)
    _, ms = expect("nagy késésű lánc (lineáris fázisú EQ, legjobb minőség)", *BIG)
    ml.check(ms > 80, f"a nagy késés ki van jelezve ({ms:.1f} ms)")

    _, ms = expect("minden modul a leghosszabb módjában", *ALL)
    ml.check(ms > 1000, f"jelzett késés: {ms:.1f} ms")
    # A konvolver az EQ-t kikapcsolja (a kettő kizárja egymást)
    _, ms = expect("minden modul és 2 s-os impulzusválasz", ir(2.0), *CONV_ON)
    ml.check(ms > 2900, f"az impulzusválasz saját késése is benne van ({ms:.1f} ms)")
    eng.send({"type": "clear_ir"}, *OFF, *BIG)

    print("[2] Váltás szóló hang közben")
    q, ms = expect("nagyról kikapcsoltra", during=OFF)
    ml.check(q == 0 and ms == 0, f"kikapcsolt láncnál a jelzés visszaáll ({q:g} ütem, {ms:.1f} ms)")
    expect("kikapcsoltról nagyra", during=BIG)

    print("[2b] Éjszakai mód: szóló film közben a kikapcsolt Limitert is bekapcsolja")
    eng.send(*OFF)
    film = Film()
    _, ms = expect("film közben bekapcsolva", during=({"type": "video_set", "key": "night", "value": True},))
    ml.check(film.state.get("status") == "playing" and film.state.get("nightLimiter") is True and ms > 0 and abs(ms - eng.dsp_ms()) < 0.5,
             f"a Limiter késése is ki van jelezve ({ms:.1f} ms)")
    _, ms = expect("a film leállítása után", during=({"type": "media", "action": "stop"},))
    ml.check(film.state.get("status") == "idle" and ms == 0, f"a jelzés visszaáll ({ms:.1f} ms)")
    eng.send({"type": "video_set", "key": "night", "value": False})
    film.ws.s.close()
    print("[3] Keresztváltó: a fő kimenet egy ütemmel és a beállított 40 ms-mal később szól")
    q, ms = expect("keresztváltó, kikapcsolt lánc", *OFF, {"type": "set_audio_opts", "opts": {"buffer": 1024}}, XO)
    ml.check(q == 1 and abs(ms - 40) < 1, f"jelzett késés: {q:g} ütem + {ms:.1f} ms (elvárt 1 + 40)")
    eng.send({"type": "set_multiout", "enabled": False}, {"type": "set_audio_opts", "opts": {"buffer": 0}})

    print("[4] Rendszerhang-felmintavételezés (külön ütemezőn futó bemenet) és nagy késésű lánc")
    subprocess.run(["pw-metadata", "-n", "settings", "0", "clock.allowed-rates", "[ 44100 48000 88200 96000 ]"], capture_output=True)
    ups = {"type": "set_audio_opts", "opts": {"rateMode": "follow", "keepAwake": False, "upsampleRule": 1, "upsampleSystemAudio": True}}
    _, ms = expect("felmintavételezés és nagy késésű lánc", *BIG, during=(ups,), wait=8.0)
    ml.check(ms > 150, f"a híd késése is ki van jelezve ({ms:.1f} ms)")
    expect("felmintavételezés után", during=({"type": "set_audio_opts", "opts": {"upsampleRule": 0, "upsampleSystemAudio": False}},), wait=5.0)

    print("[5] A kimenet saját késése (200 ms-mal késő nyelő, amely ezt jelzi is) hozzáadódik a láncéhoz")
    slow = subprocess.Popen(["pw-loopback", "--delay", "0.2", "-n", "lassu", "--capture-props", "media.class=Audio/Sink node.name=lassu_dac",
                             "--playback-props", "node.name=lassu_ki target.object=dac_a"])
    try:
        time.sleep(1.5)
        subprocess.run(["pw-cli", "set-param", str(node_id("lassu_dac")), "ProcessLatency", "{ ns: 200000000 }"], capture_output=True)
        time.sleep(0.5)
        told = reports("lassu_dac", 200)      # az 1.0-s PipeWire pw-loopbackje a saját késését még nem tudja jelezni
        eng.send({"type": "set_output_sink", "sink": "lassu_dac"})
        if told:
            _, ms = expect("lassú kimenet és nagy késésű lánc", *BIG, wait=3.0)
            ml.check(abs(ms - 200 - eng.dsp_ms()) < 1, f"jelzett késés: {ms:.1f} ms (elvárt 200 + dspMs)")
        else:
            print("  [KIHAGYVA] a próba lassú nyelője ezen a PipeWire-változaton nem jelzi a saját késését, ezért ez itt nem ellenőrizhető")
    finally:
        slow.terminate(); slow.wait()

    print("\n%s (%d hiba)" % ("SIKERTELEN" if ml.fails else "MINDEN ÉLŐ TESZT SIKERES", ml.fails))
    return 1 if ml.fails else 0


if __name__ == "__main__":
    sys.exit(main())
