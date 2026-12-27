#!/usr/bin/env python3
"""
Videó a lejátszási sorban, élő motorral, utánzott felülettel (a képet nem játssza le, a hangját a pw-play adja).
Indítás: AQ_ENGINE_PORT=<saját port> tests/live/multiout_live.sh <build> python3 -I tests/live/video_queue_live.py

Ellenőrzi: videót csak a helyi kulccsal azonosított felület játszhat, az útvonal csak neki megy ki; zene és videó között a
váltás megvárja a leállást; a saját videó hangja nem rövidíti le a láncot; szünetkor a hosszú láncban maradt hang elhallgat,
de csak akkor, ha más program nem szól; az eltűnt felület videója leállt, a helye megmarad.
"""
import array, json, math, os, struct, subprocess, sys, threading, time, wave

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS, aq_port  # noqa: E402

PORT, WORK, SR = aq_port(), os.environ.get("AQ_WORK", "/tmp"), 48000
fails = 0


def check(ok, text):
    global fails
    print(("  [OK]   " if ok else "  [HIBA] ") + text, flush=True)
    fails += 0 if ok else 1


def until(pred, sec=5.0):
    end = time.monotonic() + sec
    while time.monotonic() < end:
        if pred():
            return True
        time.sleep(0.02)
    return bool(pred())


def tone(name, freq, amp, sec):
    path = os.path.join(WORK, name)
    with wave.open(path, "wb") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
        w.writeframes(b"".join(struct.pack("<h", round(32767 * amp * math.sin(2 * math.pi * freq * i / SR))) * 2 for i in range(SR * sec)))
    return path


class Client(threading.Thread):
    """Egy kapcsolat; minden üzenetet eltesz. host: a felületet utánozza (a videó hangja egy pw-play)."""

    def __init__(self, path="/", host=False, sound=None):
        super().__init__(daemon=True)
        self.ws, self.host, self.sound = WS(PORT, path), host, sound
        self.lock, self.playing, self.stopped_at = threading.Lock(), False, 0.0
        self.msgs, self.last, self.play, self.token, self.pos, self.t0 = [], {}, None, 0, 0.0, 0.0
        self.send({"type": "hello", "client": "video_queue_live"})
        self.send({"type": "subscribe", "spectrum": 0})
        self.start()

    def send(self, m):
        with self.lock:
            self.ws.send(m)

    def ready(self, **extra):
        self.send({"type": "video_host", "ready": True, "mpv": "proba", "decoders": ["h264"], "screens": [], **extra})

    def event(self, **m):
        self.send({"type": "video_event", "token": self.token, **m})

    def sound_on(self, on):
        if on and not self.play:
            self.play = subprocess.Popen(["pw-play", "--target", "aqulify_sink", "-P", '{ application.name = "Aqulify Video" }', self.sound])
        elif not on and self.play:
            self.play.terminate(); self.play.wait(); self.play = None
            self.stopped_at = time.monotonic()
        self.playing = on
        self.event(event="position", position=self.pos, playing=on)

    def run(self):
        try:
            while True:
                op, body = self.ws.recv()
                if op != 1:
                    continue
                m = json.loads(body)
                self.msgs.append(m)
                self.last[m.get("type")] = m
                if self.host:
                    self.handle(m)
        except (EOFError, OSError):
            pass

    def handle(self, m):
        if m["type"] == "video_open":
            self.token, self.pos = m["token"], m["start"]
            self.event(event="loaded", duration=600, width=1280, height=720, fps=24, vcodec="h264")
            self.sound_on(True)
        elif m["type"] == "video_cmd" and m["token"] == self.token:
            a = m["action"]
            if a == "stop":
                self.sound_on(False)
                self.event(event="stopped")
            elif a in ("play", "pause"):
                self.sound_on(a == "play")

    def of(self, kind):
        return [m for m in self.msgs if m.get("type") == kind]

    def close(self):
        if self.play:
            self.play.terminate(); self.play.wait(); self.play = None
        self.ws.s.close()


class Level(threading.Thread):
    """A DAC A csúcsszintje 10 ms-onként, idővel"""

    def __init__(self):
        super().__init__(daemon=True)
        self.p = subprocess.Popen(["pw-record", "--target", "dac_a", "-P", "{ stream.capture.sink = true }", "--rate", str(SR),
                                   "--channels", "1", "--format", "s16", "--latency", "10ms", "--raw", "-"], stdout=subprocess.PIPE)
        self.v = []
        self.start()

    def run(self):
        while b := self.p.stdout.read(960):
            a = array.array("h", b[:len(b) // 2 * 2])
            self.v.append((time.monotonic(), max(max(a), -min(a)) / 32768 if a else 0))

    def last_above(self, limit):
        return max((t for t, x in self.v if x > limit), default=0.0)

    def now(self):
        return max((x for t, x in self.v[-10:]), default=0.0)

    def stop(self):
        self.p.terminate(); self.p.wait()


def wait_state(c, **want):
    return until(lambda: all((c.last.get("video_state") or {}).get(k) == v for k, v in want.items()))


film = os.path.join(WORK, "titkos-film.mkv")
with open(film, "wb") as f:
    f.write(b"x")
music, sound, quiet = tone("zene.wav", 440, 0.2, 20), tone("videohang.wav", 1000, 0.4, 30), tone("masik.wav", 300, 0.03, 30)
with open(os.path.join(os.environ["XDG_CONFIG_HOME"], "aqulify", "bridge.key")) as f:
    KEY = f.read().strip()

print("[1] Ki játszhat videót")
c = Client()
until(lambda: "state" in c.last and "video_state" in c.last)
check("video" in c.last["state"].get("caps", []) and c.last["video_state"]["host"] is False, "a motor jelzi a képességet; gazda még nincs")
c.ready()
c.send({"type": "queue_play", "source": "files", "paths": [film]})
until(lambda: "queue_result" in c.last)
check(c.last.get("queue_result", {}).get("error") == "no_host", "kulcs nélküli kapcsolat nem lehet gazda: %s" % c.last.get("queue_result"))
h = Client("/?key=" + KEY, host=True, sound=sound)
h.ready()
check(wait_state(c, host=True, ready=True), "a kulccsal azonosított felület a gazda")
level = Level()

print("[2] A videó elindul a sorból")
c.send({"type": "queue_play", "source": "files", "paths": [film, os.path.join(WORK, "nincs.mkv")]})
check(wait_state(c, status="playing", playing=True) and len(h.of("video_open")) == 1, "a gazda megkapta, és játszik")
o = h.of("video_open")[0]
check(o["path"] == film and o["device"] == "aqulify_sink" and o["start"] == 0 and o["screen"] == "", "a megnyitás adatai")
check(not c.of("video_open") and "titkos-film.mkv" not in json.dumps([m for m in c.msgs]), "a másik kapcsolat az útvonalat nem látja")
until(lambda: (c.last.get("status", {}).get("media") or {}).get("kind") == "video")
m = c.last["status"]["media"]
check(m.get("title") == "titkos-film" and m.get("playing") is True and m.get("kind") == "video", "a „most szól” a videóé")
check(until(lambda: level.now() > 0.2), "a hangja átmegy az Aqulify eszközön (%.2f)" % level.now())
time.sleep(0.8)
c.send({"type": "get_state"})
q = Client()
until(lambda: "state" in q.last)
cap = (q.last["state"].get("quality") or {}).get("liveCap") or {}
check(cap.get("active") is False and not [s for s in cap.get("sources", []) if "Aqulify Video" in s.get("name", "")],
      "a lánc nem rövidül le, a saját videó nem látszik idegen forrásként: %s" % cap)
q.close()

print("[3] Szünet 1 s-os láncnál")
n = SR
c.ws.send_binary(b"AEIR" + struct.pack("<5I", 1, SR, 1, n + 256, 1) + b"k" + b"\0" * (4 * n) + struct.pack("<f", 1.0) + b"\0" * (4 * 255))
c.send({"type": "set_convolver", "autogain": 0, "dry": -100, "wet": 0})
c.send({"type": "set_module_convolver", "val": 1})
time.sleep(3.0)
check(level.now() > 0.2, "a hosszú láncon át szól (%.2f)" % level.now())
c.send({"type": "media", "action": "pause"})
check(wait_state(c, status="paused"), "szünetel")
time.sleep(1.8)
tail = level.last_above(0.1) - h.stopped_at
check(tail < 0.35, "a láncban maradt hang elhallgat: %.2f s-mal a megállás után (a lánc 1 s)" % tail)
c.send({"type": "media", "action": "play"})
check(wait_state(c, status="playing", playing=True) and h.of("video_cmd")[-1].get("position") is not None, "folytatás a hely megadásával")
other = subprocess.Popen(["pw-play", "--target", "aqulify_sink", quiet])
time.sleep(2.5)
check(level.now() > 0.2, "folytatás után ismét szól (%.2f)" % level.now())
c.send({"type": "media", "action": "pause"})
wait_state(c, status="paused")
time.sleep(1.8)
tail = level.last_above(0.1) - h.stopped_at
check(0.7 < tail < 1.5, "ha más program is szól, a lánc nem ürül (a maradék %.2f s-ig hallatszik)" % tail)
check(level.now() > 0.01, "a másik program hangja megmaradt")
other.terminate(); other.wait()
c.send({"type": "set_module_convolver", "val": 0})

print("[4] Zene a videó után, videó a zene után")
c.send({"type": "media", "action": "play"})
wait_state(c, status="playing", playing=True)
stops = len([x for x in h.of("video_cmd") if x["action"] == "stop"])
c.send({"type": "player_open", "path": music})
until(lambda: len([x for x in h.of("video_cmd") if x["action"] == "stop"]) > stops)
check(until(lambda: (c.last["status"].get("media") or {}).get("title") == "zene" and c.last["status"]["media"]["playing"]) and not h.playing,
      "a zene a videó leállása után indul")
c.send({"type": "queue_jump", "index": 0})
check(until(lambda: h.playing) and until(lambda: (c.last["status"].get("media") or {}).get("kind") == "video"), "a videó leváltja a zenét")
time.sleep(0.5)
nodes = subprocess.run(["pw-dump"], capture_output=True, text=True).stdout
runs = [x for x in json.loads(nodes) if ((x.get("info") or {}).get("props") or {}).get("media.class") == "Stream/Output/Audio"
        and (x.get("info") or {}).get("state") == "running" and "player" in str(x["info"]["props"].get("node.name", ""))]
check(not runs, "a beépített lejátszó hangfolyama közben nem fut")

print("[5] Az eltűnő felület")
h.pos = 123.0
h.event(event="position", position=123.0, playing=True)
until(lambda: (c.last["status"].get("media") or {}).get("position", 0) >= 123)
h.close()
check(wait_state(c, status="idle", error="host_lost"), "a videó leálltnak számít")
h2 = Client("/?key=" + KEY, host=True, sound=sound)
h2.ready()
wait_state(c, ready=True)
c.send({"type": "media", "action": "play"})
check(until(lambda: h2.of("video_open")) and 122.9 <= h2.of("video_open")[0]["start"] < 127, "az új ablakban onnan folytatható (%s s)" %
      (h2.of("video_open") or [{}])[0].get("start"))
log = open(os.path.join(WORK, "engine.log"), encoding="utf-8", errors="replace").read()
check("titkos-film" not in log, "a film útvonala a motor naplójában sincs")
h2.close(); c.close(); level.stop()

print("\n%s (%d hiba)" % ("SIKERTELEN" if fails else "MINDEN ÉLŐ TESZT SIKERES", fails))
sys.exit(1 if fails else 0)
