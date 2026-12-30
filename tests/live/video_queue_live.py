#!/usr/bin/env python3
"""
Videó a lejátszási sorban, élő motorral, utánzott felülettel (a képet nem játssza le, a hangját a pw-play adja).
Indítás: AQ_ENGINE_PORT=<saját port> tests/live/multiout_live.sh <build> python3 -I tests/live/video_queue_live.py

Ellenőrzi: videót csak a helyi kulccsal azonosított felület játszhat, az útvonal csak neki megy ki; zene és videó között a
váltás megvárja a leállást; az éjszakai mód csak a futó láncon él; a saját videó hangja nem rövidíti le a láncot; szünetkor a hosszú láncban maradt hang elhallgat,
de csak akkor, ha más program nem szól; az eltűnt felület videója leállt, a helye megmarad.
"""
import array, http.server, json, math, os, struct, subprocess, sys, threading, time, urllib.request, wave
from xml.sax.saxutils import escape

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

    def __init__(self, path="/", host=False, sound=None, port=PORT):
        super().__init__(daemon=True)
        self.ws, self.host, self.sound = WS(port, path), host, sound
        self.lock, self.playing, self.stopped_at = threading.Lock(), False, 0.0
        self.msgs, self.last, self.play, self.token, self.pos, self.t0 = [], {}, None, 0, 0.0, 0.0
        self.deaf = False   # igaz: a leállítást nem jelzi vissza (lefagyott ablak)
        self.slow, self.overlap = 0.0, None   # ennyit késik a leállás; szólt-e már a motor lejátszója, amikor a film elhallgatott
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
            t = time.monotonic()
            self.play.kill(); self.play.wait(); self.play = None   # azonnal, a saját pufferét ne játssza végig
            self.stopped_at = t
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
            if a == "stop" and self.deaf:
                pass
            elif a == "stop":
                if self.slow:
                    time.sleep(self.slow)
                    self.overlap = player_runs()
                self.sound_on(False)
                self.event(event="stopped")
            elif a in ("play", "pause"):
                self.sound_on(a == "play")
            elif a == "seek":
                self.pos = m["position"]
                self.event(event="position", position=self.pos, playing=self.playing)
            elif a == "set" and m["key"] == "fullscreen":
                self.event(event="view", fullscreen=m["value"], screen="")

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
        cmd = ["pw-record", "--target", "dac_a", "-P", "{ stream.capture.sink = true }", "--rate", str(SR),
               "--channels", "1", "--format", "s16", "--latency", "10ms", "--raw", "-"]
        if "--raw" not in subprocess.run(["pw-record", "--help"], capture_output=True, text=True).stdout:   # pl. PipeWire 1.0 (Ubuntu 24.04)
            cmd = ["parec", "-d", "dac_a.monitor", f"--rate={SR}", "--channels=1", "--format=s16le", "--latency-msec=10"]
        self.p = subprocess.Popen(cmd, stdout=subprocess.PIPE)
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


def player_runs():
    """Fut-e a beépített lejátszó hangfolyama."""
    nodes = json.loads(subprocess.run(["pw-dump"], capture_output=True, text=True).stdout)
    return any(((x.get("info") or {}).get("props") or {}).get("media.class") == "Stream/Output/Audio" and x["info"].get("state") == "running"
               and "player" in str(x["info"]["props"].get("node.name", "")) for x in nodes)


def wait_state(c, **want):
    return until(lambda: all((c.last.get("video_state") or {}).get(k) == v for k, v in want.items()))


# Foglalt porton egy másik munkamenet motorja válaszolna, és a próba azt mérné.
pid, lis = os.environ.get("AQ_ENGINE_PID"), subprocess.run(["ss", "-ltnp", "sport = :%d" % PORT], capture_output=True, text=True).stdout
if pid and "pid=%s," % pid not in lis:
    print("  [HIBA] a %d-es porton nem a saját motor (PID %s) figyel:\n%s" % (PORT, pid, lis))
    sys.exit(2)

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
check(wait_state(c, status="paused"), "szünetel: %s" % c.last["video_state"].get("status"))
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

print("[3b] Éjszakai mód: csak a futó láncon, a felhasználó beállítása marad")
c.send({"type": "media", "action": "play"})
wait_state(c, status="playing", playing=True)
path = lambda: (c.last.get("status") or {}).get("path") or {}


def chain():   # a Kompresszor és a Limiter kapcsolója, ahogy egy most csatlakozó felület látja
    x = Client()
    until(lambda: "state" in x.last)
    x.close()
    return x.last["state"].get("compressor"), json.dumps(x.last["state"].get("modules"), sort_keys=True)


before = chain()
check("night" in c.last["video_state"].get("features", []) and until(lambda: path().get("limLat") == 0 and path().get("dspTransparent")), "a motor jelzi a képességet; a lánc átlátszó")
c.send({"type": "video_set", "key": "night", "value": True})
check(until(lambda: c.last["video_state"].get("prefs") == {"night": True} and c.last["video_state"].get("nightLimiter") is True), "bekapcsolva, a Limitert is ő kapcsolta be")
check(until(lambda: path().get("limLat", 0) > 0 and path().get("dspTransparent") is False), "a futó láncban szól, a késését a motor jelenti (%s minta)" % path().get("limLat"))
check(chain() == before, "a felhasználó Kompresszora és Limitere változatlan")
c.send({"type": "media", "action": "stop"})
check(until(lambda: path().get("limLat") == 0 and path().get("dspTransparent")), "leállítás után a lánc a régi")
c.send({"type": "media", "action": "play"})
wait_state(c, status="playing", playing=True)
check(until(lambda: path().get("limLat", 0) > 0), "a film újra indul: magától él")
c.send({"type": "set_compressor", "amount": 40})
check(until(lambda: c.last["video_state"].get("prefs") == {"night": False} and path().get("limLat") == 0), "a Kompresszor állítására kikapcsol")
c.send({"type": "media", "action": "pause"})
wait_state(c, status="paused")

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
check(not player_runs(), "a beépített lejátszó hangfolyama közben nem fut")

print("[5] Az eltűnő felület")
h.pos = 123.0
h.event(event="position", position=123.0, playing=True)
until(lambda: (c.last["status"].get("media") or {}).get("position", 0) >= 123)
h.close()
check(wait_state(c, status="idle", error="host_lost"), "a videó leálltnak számít")
h2 = Client("/?key=" + KEY, host=True, sound=sound)
h2.ready(features=["remember", "audiofile"])
wait_state(c, ready=True)
c.send({"type": "media", "action": "play"})
check(until(lambda: h2.of("video_open")) and 122.9 <= h2.of("video_open")[0]["start"] < 127, "az új ablakban onnan folytatható (%s s)" %
      (h2.of("video_open") or [{}])[0].get("start"))
print("[6] Távirányító: párosított, távoli kliens")
RPORT = 28930
c.send({"type": "set_remote", "enabled": True, "port": RPORT})
until(lambda: any(len(str(m.get("code", ""))) == 6 for m in c.of("remote")))
r = next(m for m in reversed(c.of("remote")) if len(str(m.get("code", ""))) == 6)
p = Client(f"/?pair={r['code']}&client=aqulify_remote&name=Teszt&app=" + "ab" * 16, port=r.get("port", RPORT))
check(until(lambda: "paired" in p.last and "video_state" in p.last), "párosítva, a videó állapotát megkapta")
c.send({"type": "remote_set_admin", "id": p.last["paired"]["id"], "admin": True})   # filmet távolról csak rendszergazda lát és indít
until(lambda: any(m.get("admin") is True for m in p.of("machine")))
p.send({"type": "video_list"})
until(lambda: "video_list" in p.last)
items = (p.last.get("video_list") or {}).get("items") or [{}]
check(items[0].get("title") == "titkos-film" and items[0].get("available") is True and items[0].get("position", 0) > 100,
      "a filmek listája: %s" % items)
vid = items[0].get("id", "")
p.ready()
p.send({"type": "queue_play", "source": "files", "paths": [film]})
until(lambda: "queue_result" in p.last)
check(p.last.get("queue_result", {}).get("error") == "remote" and not p.of("video_open"),
      "távolról sem útvonal, sem gazda-szerep nem fogadható el")
p.last.pop("queue_result", None)
p.send({"type": "queue_play", "source": "videos", "ids": ["v_0000000000000000", film]})
until(lambda: "queue_result" in p.last)
check(p.last.get("queue_result", {}).get("error") == "unknown", "ismeretlen azonosító elutasítva")
URL = "https://pelda.test/filmek/Halozati%20film.mkv?kulcs=TITOKKULCS"
p.last.pop("queue_result", None)
p.send({"type": "queue_play", "source": "url", "url": URL})
until(lambda: "queue_result" in p.last)
check(p.last.get("queue_result", {}).get("error") == "remote", "hálózati címet távoli kliens nem adhat meg")
for bad in ("file://" + film, film, "ftp://pelda.test/x.mkv"):
    c.last.pop("queue_result", None)
    c.send({"type": "queue_play", "source": "url", "url": bad})
    until(lambda: "queue_result" in c.last)
    check(c.last.get("queue_result", {}).get("error") == "bad_url", "címként elutasítva: " + bad.split(":")[0][:12])
c.send({"type": "queue_play", "source": "url", "url": URL})
check(until(lambda: h2.of("video_open")[-1]["path"] == URL) and wait_state(p, title="Halozati film"), "a http(s) cím a felületé, a többiek a film címét látják")
opens = len(h2.of("video_open"))
p.send({"type": "queue_play", "source": "videos", "ids": [vid]})
check(until(lambda: len(h2.of("video_open")) == opens + 1) and wait_state(p, status="playing", playing=True), "a film távolról indul")
p.send({"type": "media", "action": "seek", "position": 300})
check(until(lambda: abs(((p.last.get("status") or {}).get("media") or {}).get("position", 0) - 300) < 5),
      "tekerés; a hely a „media” mezőben jön")
p.send({"type": "video_set", "key": "sid", "value": 2})
check(until(lambda: (p.last["video_state"].get("settings") or {}).get("sid") == 2), "feliratváltás")
shots = lambda: len([x for x in h2.of("video_cmd") if x["action"] == "snapshot"])
p.send({"type": "video_set", "key": "snapshot", "value": True})
check(until(lambda: shots() == 1), "pillanatkép: rendszergazda távolról is kérheti")
c.send({"type": "remote_set_admin", "id": p.last["paired"]["id"], "admin": False})
until(lambda: p.last["machine"].get("admin") is False)
p.send({"type": "video_set", "key": "snapshot", "value": True})
p.send({"type": "video_set", "key": "night", "value": True})   # ugyanazon a kapcsolaton később megy: ha ez megjött, az előző is
check(until(lambda: (c.last["video_state"].get("prefs") or {}).get("night") is True) and shots() == 1,
      "sima párosított telefon: képet nem menthet a gépre, az éjszakai mód az övé marad")
p.send({"type": "video_set", "key": "night", "value": False})
c.send({"type": "video_set", "key": "snapshot", "value": True})
check(until(lambda: shots() == 2), "a gép saját felületéről menthető")
c.send({"type": "remote_set_admin", "id": p.last["paired"]["id"], "admin": True})
until(lambda: p.last["machine"].get("admin") is True)
extra = os.path.join(WORK, "Rendezoi hang.flac")   # külön hangfájl: a felhasználó az ablakban választja
h2.event(event="audiotrack", path=extra)
check(wait_state(c, audioFile={"name": "Rendezoi hang.flac", "missing": False}), "külön hangfájl: a helyi felület a nevét látja")
p.send({"type": "queue_play", "source": "videos", "ids": [vid]})
check(until(lambda: h2.of("video_open")[-1].get("audioFile") == extra) and wait_state(p, status="playing", playing=True), "külön hangfájl: a következő megnyitás viszi")
p.send({"type": "media", "action": "pause"})
check(wait_state(p, status="paused"), "szünet")
p.send({"type": "media", "action": "play"})
wait_state(p, status="playing", playing=True)
p.send({"type": "video_set", "key": "fullscreen", "value": True})
check(wait_state(p, fullscreen=True), "teljes képernyő, a felület visszajelzésével")
time.sleep(1.0)
before = len(p.of("video_state"))
time.sleep(3.0)
check(len(p.of("video_state")) - before <= 2,
      "nyugodt lejátszás alatt nem jön sorozatban állapot (%d db 3 s alatt)" % (len(p.of("video_state")) - before))

print("[7] Szobamérés alatt film nem szól, utána mindig indítható")


def film_starts():
    c.last.pop("queue_result", None)
    c.send({"type": "queue_play", "source": "files", "paths": [film]})
    return wait_state(c, status="playing", playing=True)


def film_refused():
    c.last.pop("queue_result", None)
    n = len(h2.of("video_open"))
    c.send({"type": "queue_play", "source": "files", "paths": [film]})
    until(lambda: "queue_result" in c.last)
    return (c.last.get("queue_result") or {}).get("error") == "measuring" and len(h2.of("video_open")) == n


def measure(sec):
    k = Client()
    k.send({"type": "start_measurement", "channel": "left", "duration": sec, "level_db": -30, "input_device": "dac_a"})
    return k


def signal(k):
    return until(lambda: any(m.get("step_id") == "sweep_playback" for m in k.of("measurement_progress")), 15)


def over(k):   # a mérés vége, bármelyik módon
    return until(lambda: any(k.of(t) for t in ("measurement_result", "measurement_error", "measurement_stopped")), 30)


check(film_starts(), "a film szól")
k = measure(15)
check(signal(k) and until(lambda: not h2.playing) and wait_state(c, error="measuring"), "a mérőjel előtt a film leáll, és az ok látszik")
check(film_refused(), "mérőjel alatt film nem indul")
k.send({"type": "stop_measurement"})
check(over(k) and film_starts(), "leállított mérés után a film elindul")
k.close()
h2.deaf = True   # a film ablaka nem felel: a mérőjel nem szólalhat meg rá
k = measure(3)
check(over(k) and any(m.get("error") == "PLAYBACK_FAILED" for m in k.of("measurement_error")), "ha a film nem áll le, a mérés hibával ér véget")
h2.deaf = False
h2.sound_on(False)
h2.event(event="stopped")
check(film_starts(), "hibával végződött mérés után a film elindul")
k.close()
k = measure(3)
check(signal(k) and film_refused(), "újabb mérés: a film ismét tiltva")
k.close()
check(until(film_starts, 30), "bezárt ablak után a mérés lefut, és a film elindul")

print("[8] Más hang indítása szóló film közben: elsőre sikerül, és a film előbb elhallgat")
h2.slow = 0.4


def takes_over(what, start, done):
    """start egyszer indítja az új hangot; done: szól-e már."""
    film_starts()
    h2.overlap = None
    start()
    ok = until(done, 8) and until(player_runs, 3)
    check(ok and h2.overlap is False and not h2.playing, "%s (szól: %s, a film elhallgatásakor szólt-e már: %s)" % (what, ok, h2.overlap))


def media():
    return (c.last["status"].get("media") or {})


takes_over("helyi fájl", lambda: c.send({"type": "player_open", "path": music}), lambda: media().get("title") == "zene" and media().get("playing"))
ks = []
takes_over("mérőjel", lambda: ks.append(measure(5)), lambda: signal(ks[0]))
check(not ks[0].of("measurement_error"), "  hibaüzenet nélkül")
ks[0].send({"type": "stop_measurement"})
over(ks[0])
ks[0].close()


class Files(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        live = self.path == "/ado.mp3"   # adó: vége nincs, folyamatosan küld
        with open(os.path.join(HERE, "..", "data", "player_stereo44.mp3") if live else os.path.join(WORK, os.path.basename(self.path)), "rb") as f:
            body = f.read()
        self.send_response(200)
        self.send_header("Content-Type", "audio/mpeg" if live else "audio/wav")
        if not live:
            self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body * (10 if live else 1))
            while live:
                self.wfile.write(body)
                time.sleep(0.2)
        except OSError:
            pass


def serve(ip):
    srv = http.server.ThreadingHTTPServer((ip, 0), Files)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return "http://%s:%d/" % (ip, srv.server_address[1])


def upnp(on):
    c.last.pop("audio_opts", None)
    c.send({"type": "set_audio_opts", "opts": {"upnp": on}})
    until(lambda: "audio_opts" in c.last)
    return (c.last.get("audio_opts") or {}).get("upnpState") or {}


def soap(action, **args):
    avt = "urn:schemas-upnp-org:service:AVTransport:1"
    body = ('<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><u:%s xmlns:u="%s">%s</u:%s></s:Body></s:Envelope>'
            % (action, avt, "".join("<%s>%s</%s>" % (k, escape(str(v)), k) for k, v in args.items()), action))
    r = urllib.request.Request(base + "/ctl/avt", data=body.encode(), headers={"Content-Type": "text/xml", "SOAPACTION": '"%s#%s"' % (avt, action)})
    with urllib.request.urlopen(r, timeout=8) as a:
        return a.read().decode()


up = upnp(True)
if up.get("addresses"):   # csak magánhálózati címen
    ip = up["addresses"][0]
    base, src = "http://%s:%d" % (ip, up["port"]), serve(ip)
    film_starts()
    soap("SetAVTransportURI", InstanceID=0, CurrentURI=src + "masik.wav", CurrentURIMetaData="")
    takes_over("UPnP", lambda: soap("Play", InstanceID=0, Speed=1), lambda: "PLAYING" in soap("GetTransportInfo", InstanceID=0))
else:
    print("  [FIGY] nincs magánhálózati cím: az UPnP kimarad")
upnp(False)
# A rádió csak nyilvános címről játszik; a címet a próba saját, elszigetelt hálózata adja (AQ_RADIO_TEST_IP)
if os.environ.get("AQ_RADIO_TEST_IP"):
    src = serve(os.environ["AQ_RADIO_TEST_IP"])
    radio = lambda: c.last["status"].get("radio") or {}
    takes_over("rádió", lambda: c.send({"type": "radio_try", "name": "Próbaadó", "url": src + "ado.mp3"}), lambda: radio().get("state") == "playing")
    check(not radio().get("error"), "  hiba nélkül: %s" % radio())
    c.send({"type": "radio_stop"})
else:
    print("  [FIGY] nincs AQ_RADIO_TEST_IP: a rádió kimarad")
h2.slow = 0.0
film_starts()
h2.close()
wait_state(c, status="idle", error="host_lost")
p.last.pop("queue_result", None)
p.send({"type": "queue_play", "source": "videos", "ids": [vid]})
until(lambda: "queue_result" in p.last)
check(p.last.get("queue_result", {}).get("error") == "no_host" and wait_state(p, error="no_host"),
      "nyitott ablak nélkül a távirányító megkapja az okot")
seen = json.dumps(p.msgs, ensure_ascii=False)
check("titkos-film.mkv" not in seen and WORK not in seen and "TITOKKULCS" not in seen and "pelda.test" not in seen and "Rendezoi" not in seen,
      "a távoli kliens egyetlen üzenetben sem lát útvonalat (%d üzenet)" % len(p.msgs))
c.send({"type": "set_remote", "enabled": False})
time.sleep(0.3)
log = open(os.path.join(WORK, "engine.log"), encoding="utf-8", errors="replace").read()
check("titkos-film" not in log and "TITOKKULCS" not in log and "Rendezoi" not in log, "a film és a külön hangfájl útvonala, címe a motor naplójában sincs")
p.close(); c.close(); level.stop()

print("\n%s (%d hiba)" % ("SIKERTELEN" if fails else "MINDEN ÉLŐ TESZT SIKERES", fails))
sys.exit(1 if fails else 0)
