#!/usr/bin/env python3
"""Haladó hangkimenet élő tesztje (Linux): pufferméret, ébren tartás, mintavétel, újramintavételezés, jelút.

Indítás: tests/live/multiout_live.sh <build> python3 -I tests/live/audio_opts_live.py
(a környezet: elszigetelt PipeWire, két null-nyelő: dac_a, dac_b; AQ_PORT, AQ_WORK).
"""
import json, os, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wsclient import WS  # noqa: E402

PORT = int(os.environ.get("AQ_PORT", "47810"))
WORK = os.environ.get("AQ_WORK", "/tmp")
fails = 0


def find_engine_by_port():
    """Tartalék, ha a keretszkript nem adta át a PID-et: az aqulify-engine, amelyik a saját portunkkal fut."""
    for d in os.listdir("/proc"):
        if not d.isdigit():
            continue
        try:
            with open(f"/proc/{d}/cmdline", "rb") as f:
                args = [a.decode("utf-8", "ignore") for a in f.read().split(b"\0") if a]
        except OSError:
            continue
        if args and os.path.basename(args[0]) == "aqulify-engine" and "--port" in args \
                and args.index("--port") + 1 < len(args) and args[args.index("--port") + 1] == str(PORT):
            return int(d)
    return 0


def engine_alive(pid):
    """A saját motor fut-e még. A zombi már kilépett (a keretszkript csak a teszt után várja be)."""
    try:
        with open(f"/proc/{pid}/stat") as f:
            return f.read().rsplit(")", 1)[1].split()[0] != "Z"
    except (OSError, IndexError):
        return False


# A saját motor PID-je (multiout_live.sh: AQ_ENGINE_PID). Nem gépszintű keresés: a gépen más próba motorja is
# futhat (másik porton), az nem befolyásolhatja az eredményt.
ENGINE_PID = int(os.environ.get("AQ_ENGINE_PID", "0") or 0) or find_engine_by_port()


def check(ok, msg):
    global fails
    print(("  [OK]   " if ok else "  [HIBA] ") + msg)
    if not ok:
        fails += 1


def opts(**kw):
    """Beállítás küldése (üres: csak lekérdezés); a válasz az aktuális beállítás és a képességek."""
    ws = WS(PORT)
    ws.send({"type": "hello", "client": "audio_opts_live"})
    ws.send({"type": "set_audio_opts" if kw else "get_audio_opts", "opts": kw})
    m = ws.wait_type("audio_opts", limit=2000)
    ws.s.close()
    return m


def status():
    ws = WS(PORT)
    ws.send({"type": "hello", "client": "audio_opts_live"})
    ws.send({"type": "subscribe", "spectrum": 0})
    m = ws.wait_type("status", limit=5000)
    ws.s.close()
    return (m or {}).get("path", {})


def nodes():
    out = subprocess.run(["pw-dump"], capture_output=True, text=True).stdout
    res = {}
    for o in json.loads(out or "[]"):
        if o.get("type") != "PipeWire:Interface:Node":
            continue
        info = o.get("info", {})
        props = info.get("props", {})
        res[props.get("node.name", "")] = {"state": info.get("state"), "props": props}
    return res


def setting(key):
    out = subprocess.run(["pw-metadata", "-n", "settings", "0"], capture_output=True, text=True).stdout
    tag = f"key:'{key}' value:'"
    p = out.find(tag)
    return out[p + len(tag):out.find("'", p + len(tag))] if p >= 0 else None


def tone(path, seconds=4):
    import math, struct, wave
    sr = 48000
    w = wave.open(path, "wb")
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(sr)
    fr = bytearray()
    for i in range(sr * seconds):
        s = int(0.2 * math.sin(2 * math.pi * 440 * i / sr) * 32767)
        fr += struct.pack("<hh", s, s)
    w.writeframes(bytes(fr)); w.close()


print("Haladó hangkimenet")
check(ENGINE_PID > 0 and engine_alive(ENGINE_PID), f"a saját motor megvan (PID {ENGINE_PID}, port {PORT})")
m = opts()
check(m is not None and m.get("opts", {}).get("buffer") == 0 and m.get("caps", {}).get("buffer") is True,
      f"alapállapot: automatikus puffer, a képességek megvannak ({json.dumps(m and m.get('opts'))})")
orig_allowed, orig_force = setting("clock.allowed-rates"), setting("clock.force-rate")

# --- pufferméret
m = opts(buffer=256)
time.sleep(0.8)
n = nodes()
lat = str(n.get("aqulify_sink", {}).get("props", {}).get("node.latency"))
check(m["opts"]["buffer"] == 256 and lat == "256/48000", f"puffer 256: node.latency = {lat}")
t = os.path.join(WORK, "ao_tone.wav")
tone(t)
p = subprocess.Popen(["pw-play", "--target", "aqulify_sink", t])
time.sleep(2.0)
st = status()
check(0 < st.get("quantum", 0) <= 256, f"lejátszás közben a quantum ≤ 256: {st.get('quantum')} ({st.get('bufMs')} ms)")
check(st.get("transparent") is True and st.get("load", -1) >= 0,
      f"jelút: bitpontos = {st.get('transparent')}, terhelés {st.get('load')} %, túllépés {st.get('overruns')}")
p.wait()
m = opts(buffer=1000)
check(m["opts"]["buffer"] == 1024, f"ismeretlen érték a legközelebbire kerekítve: 1000 -> {m['opts']['buffer']}")
m = opts(buffer=0)
time.sleep(0.8)
lat = nodes().get("aqulify_sink", {}).get("props", {}).get("node.latency")
check(m["opts"]["buffer"] == 0 and lat in (None, f"{setting('clock.quantum')}/48000"),
      f"automatikus puffer: a rendszer alapértéke ({lat})")

# --- ébren tartás
m = opts(keepAwake=True)
time.sleep(2.0)
n = nodes()
ka = n.get("aqulify_sink_keepalive")
check(ka is not None and ka["state"] == "running", f"ébren tartás: a csendes hangfolyam fut ({ka and ka['state']})")
check(n.get("dac_a", {}).get("state") == "running", f"ébren tartás: a hangkártya fut, ha senki nem játszik ({n.get('dac_a', {}).get('state')})")
check(status().get("keepAwake") is True, "jelút: ébren tartás jelezve")
opts(keepAwake=False)
time.sleep(1.5)
n = nodes()
check("aqulify_sink_keepalive" not in n, "ébren tartás ki: a hangfolyam megszűnt")
check(n.get("dac_a", {}).get("state") != "running", f"ébren tartás ki: a hangkártya nem fut ({n.get('dac_a', {}).get('state')})")

# --- mintavétel
opts(rateMode="follow")
time.sleep(0.5)
# nagy felbontás (A rész): a forrás követése 352,8–768 kHz-ig
check(setting("clock.allowed-rates") == "[ 44100 48000 88200 96000 176400 192000 352800 384000 705600 768000 ]" and setting("clock.force-rate") == "0",
      f"forrást követő: allowed-rates = {setting('clock.allowed-rates')}")
opts(rateMode="fixed", fixedRate=96000)
time.sleep(0.5)
check(setting("clock.force-rate") == "96000", f"rögzített 96 kHz: force-rate = {setting('clock.force-rate')}")
opts(rateMode="system")
time.sleep(0.5)
check(setting("clock.allowed-rates") == orig_allowed and setting("clock.force-rate") == orig_force,
      f"rendszer: az eredeti visszaállt ({setting('clock.allowed-rates')}, {setting('clock.force-rate')})")

# --- a beépített lejátszó: „A forrást követi” mellett a gráf a fájl mintavételére vált (ébren tartással is)
flac = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data", "player_stereo44.flac")
engine_log_path = os.path.join(WORK, "engine.log")
for keep in (False, True):
    log_pos = os.path.getsize(engine_log_path) if os.path.exists(engine_log_path) else 0
    opts(rateMode="follow", keepAwake=keep)
    time.sleep(1.0)
    ws = WS(PORT)
    ws.send({"type": "hello", "client": "audio_opts_live"})
    ws.send({"type": "player_open", "path": os.path.abspath(flac)})
    ws.wait_type("player_result", limit=200)
    time.sleep(3.5)
    st = status()
    ws2 = WS(PORT); ws2.send({"type": "hello", "client": "audio_opts_live"}); ws2.send({"type": "subscribe", "spectrum": 0})
    sm = ws2.wait_type("status", limit=5000) or {}
    ws2.s.close()
    check(sm.get("sr") == 44100 and st.get("playerRate") == 44100,
          f"forrást követő, ébren tartás {'be' if keep else 'ki'}: a gráf {sm.get('sr')} Hz, a lejátszó {st.get('playerRate')} Hz")
    if keep:
        check(status().get("keepAwake") is False, "lejátszás közben az ébren tartás szünetel (a hangkártya úgyis szól)")
    ws.send({"type": "player_stop"})
    ws.wait_type("player_result", limit=200)
    ws.s.close()
    time.sleep(2.5)
    if keep:
        check(status().get("keepAwake") is True, "a lejátszás vége után az ébren tartás visszakapcsolt")
        if os.path.exists(engine_log_path):
            with open(engine_log_path, "r", encoding="utf-8", errors="replace") as lf:
                lf.seek(log_pos)
                delta = lf.read()
            ka_on = delta.count("[PipeWire] Hangkártya ébren tartása: be")
            ka_off = delta.count("[PipeWire] Hangkártya ébren tartása: ki")
            check(ka_on == 1 and ka_off == 0,
                  f"ébren tartás naplózaj nélkül (beépített lejátszó nyitás/zárás): be={ka_on} (várt 1), ki={ka_off} (várt 0)")
opts(rateMode="system", keepAwake=False)
time.sleep(0.5)

# --- újramintavételezés a további kimeneteken
ws = WS(PORT)
ws.send({"type": "hello", "client": "audio_opts_live"})
ws.send({"type": "set_multiout", "enabled": True, "mode": "zones", "outputs": [{}, {"sink": "dac_b"}]})
ws.wait_type("multiout", limit=2000)
ws.s.close()
opts(resampleQuality=10)
time.sleep(1.5)
z = nodes().get("aqulify_sink_zone2_output")
check(z is not None and str(z["props"].get("resample.quality")) == "10",
      f"újramintavételezés minősége a 2. kimeneten: {z and z['props'].get('resample.quality')}")

# --- megmarad és leálláskor a rendszer visszaáll
opts(rateMode="follow")
time.sleep(0.3)
saved = open(os.path.join(os.environ.get("XDG_CONFIG_HOME", ""), "aqulify", "audio.json")).read()
check('"rateMode":"follow"' in saved and '"resampleQuality":10' in saved, f"mentve: {saved}")
ws = WS(PORT)
ws.send({"type": "hello", "client": "audio_opts_live"})
ws.send({"type": "player_open", "path": os.path.abspath(flac)})   # leállás szóló lejátszóval (régen itt omlott össze)
time.sleep(1.5)
ws.send({"type": "engine_quit"})
time.sleep(2.0)
for _ in range(30):
    if not engine_alive(ENGINE_PID):
        break
    time.sleep(0.1)
check(ENGINE_PID > 0 and not engine_alive(ENGINE_PID),
      f"a saját motor (PID {ENGINE_PID}) leállt szóló lejátszóval (a kilépési kódot a multiout_live.sh ellenőrzi)")
check(setting("clock.allowed-rates") == orig_allowed, f"leálláskor a mintavétel visszaállt ({setting('clock.allowed-rates')})")

print("SIKERES" if fails == 0 else f"{fails} HIBA")
sys.exit(1 if fails else 0)
