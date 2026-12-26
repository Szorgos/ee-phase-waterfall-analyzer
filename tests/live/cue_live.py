#!/usr/bin/env python3
"""
Egy fájlba mentett lemez (CUE) élő tesztje valódi motorral, a felület üzeneteivel.
Indítás: AQ_ENGINE_PORT=<saját port> tests/live/multiout_live.sh <build> python3 -I tests/live/cue_live.py

Ellenőrzi: a zenei mappa megadása után a lemez albumként, a számaival látszik; a Mappák nézetben a nagy fájl is ott van;
az album lejátszásakor a „most szól” a számhatáron vált, a hossz és a tekerés a számé; a felvett kimenet (null-nyelő)
egyetlen, törés nélküli szinusz a számhatárokon át; a nagy fájl a mappából egyben indul.
"""
import math, os, struct, subprocess, sys, time, wave

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS, aq_port  # noqa: E402

PORT = aq_port()
WORK = os.environ.get("AQ_WORK", "/tmp")
SR, FREQ, SECONDS = 48000, 997.0, 16
fails = 0


def check(ok, text):
    global fails
    print(("  [OK]   " if ok else "  [HIBA] ") + text, flush=True)
    if not ok:
        fails += 1


root = os.path.join(WORK, "zene", "Lemez")
os.makedirs(root)
with wave.open(os.path.join(root, "lemez.wav"), "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(3)
    w.setframerate(SR)
    amp = 0.25 * 8388607
    w.writeframes(b"".join(round(amp * math.sin(2 * math.pi * FREQ * i / SR)).to_bytes(3, "little", signed=True) * 2
                           for i in range(SR * SECONDS)))
# régi, Windows-1250 kódolású CUE, magyar ékezetekkel
cue = ('PERFORMER "Őrült Tűz"\r\nTITLE "Lemez"\r\nFILE "lemez.wav" WAVE\r\n'
       'TRACK 01 AUDIO\r\nTITLE "Első"\r\nINDEX 01 00:00:00\r\nTRACK 02 AUDIO\r\nTITLE "Második"\r\nINDEX 01 00:04:33\r\n'
       'TRACK 03 AUDIO\r\nTITLE "Harmadik"\r\nINDEX 01 00:07:11\r\n')
with open(os.path.join(root, "lemez.cue"), "wb") as f:
    f.write(cue.encode("cp1250"))

ws = WS(PORT)
ws.send({"type": "hello", "client": "cue_live"})
ws.send({"type": "subscribe", "spectrum": 0})


def ask(msg, answer):
    ws.send(msg)
    return ws.wait_type(answer, limit=4000) or {}


def media():
    return (ws.wait_type("status", limit=4000) or {}).get("media") or {}


ask({"type": "library_set_roots", "roots": [os.path.join(WORK, "zene")]}, "library")
albums = {}
for _ in range(100):
    albums = ask({"type": "library_albums", "offset": 0, "limit": 100}, "library_albums")
    if albums.get("total"):
        break
    time.sleep(0.1)
items = albums.get("items") or [{}]
check(albums.get("total") == 1 and items[0].get("title") == "Lemez" and items[0].get("artist") == "Őrült Tűz" and items[0].get("tracks") == 3,
      f"egy album, 3 szám: {items[0].get('artist')} / {items[0].get('title')}")
tracks = ask({"type": "library_album", "id": items[0].get("id")}, "library_album").get("tracks") or []
check([t["title"] for t in tracks] == ["Első", "Második", "Harmadik"], "a számok címe és sorrendje")

folder = ask({"type": "library_folder", "id": ""}, "library_folder")
folder = ask({"type": "library_folder", "id": folder["folders"][0]["id"]}, "library_folder")
folder = ask({"type": "library_folder", "id": folder["folders"][0]["id"]}, "library_folder")
whole = [t for t in folder["tracks"] if t["title"] == "lemez"]
check(len(folder["tracks"]) == 4 and len(whole) == 1 and abs(whole[0]["duration"] - SECONDS) < 0.01, "a Mappák nézetben a nagy fájl és a 3 szám")

rec = os.path.join(WORK, "cue_felvetel.wav")
BOUNDS = (4 + 33 / 75, 7 + 11 / 75)


def start_recording():
    p = subprocess.Popen(["pw-record", "-P", "{ stream.capture.sink=true }", "--target", "dac_a", "--rate", str(SR), "--channels", "2",
                          "--format", "f32", rec], stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    return p


def breaks():
    """A felvétel törései: (hely a hang kezdetétől, hossz s-ban), és a felvett hang hossza. A szinuszra
    x[n] = 2cos(w)x[n-1] - x[n-2]; a kihagyott vagy ismételt minta ezen kilóg."""
    raw = open(rec, "rb").read()
    at = raw.find(b"data") + 8
    n = (len(raw) - at) // 8
    left = struct.unpack(f"<{n * 2}f", raw[at:at + n * 8])[0::2]
    peak = max(map(abs, left), default=0)
    if peak < 0.01:
        return None, 0
    first = next(i for i, v in enumerate(left) if abs(v) > peak * 0.05)
    k = 2 * math.cos(2 * math.pi * FREQ / SR)
    out = []
    for i in range(first + SR // 4, min(n, first + SR * 11)):
        if abs(left[i] - k * left[i - 1] + left[i - 2]) > peak * 0.002:
            if out and i - out[-1][1] < 2000:
                out[-1][1] = i
            else:
                out.append([i, i])
    return [(round((a - first) / SR, 3), round((b - a) / SR, 4)) for a, b in out], (n - first) / SR


recorder = start_recording()
q = ask({"type": "queue_play", "source": "album", "id": items[0].get("id")}, "queue")
check(len(q.get("items") or []) == 3, "az album a sorban")
seen = []
end = time.time() + 12
while time.time() < end:
    m = media()
    if m.get("title") and (not seen or seen[-1][0] != m["title"]):
        seen.append((m["title"], m.get("position", -1), m.get("duration", -1)))
check([s[0] for s in seen] == ["Első", "Második", "Harmadik"], f"a most szól a határokon vált: {seen}")
check(len(seen) == 3 and all(s[1] < 1.0 for s in seen) and abs(seen[1][2] - (7 + 11 / 75 - 4 - 33 / 75)) < 0.01, "minden szám a saját elejétől számol, a hossz a számé")
recorder.terminate()
recorder.wait()

ws.send({"type": "media", "action": "seek", "position": 6.0})
until = time.time() + 1.5
while time.time() < until:   # a tekerés előtti, még sorban álló állapotok után a legfrissebb számít
    m = media()
check(m.get("title") == "Harmadik" and 6.5 <= m.get("position", 0) <= 8.86, f"tekerés 6 s-ra a számon belül, 1,5 s múlva: {m.get('position')}")

q = ask({"type": "queue_play", "source": "folder", "id": folder["id"], "start": whole[0]["id"]}, "queue")
time.sleep(0.5)
for _ in range(3):
    m = media()
check(len(q.get("items") or []) == 1 and abs(m.get("duration", 0) - SECONDS) < 0.01 and m.get("title") == "lemez", "a nagy fájl a mappából egyben szól")
ws.send({"type": "player_stop"})

# A kimenet a két számhatáron át. Túlterhelt gépen a hangszerver egy-egy egész ütemet kihagyhat (bárhol a szám közben); a
# számhatár hibája viszont minden felvételen ott lenne, ezért legfeljebb háromból egy hibátlan felvétel kell.
for attempt in range(3):
    if attempt:
        recorder = start_recording()
        ask({"type": "queue_play", "source": "album", "id": items[0].get("id")}, "queue")
        end = time.time() + 11.8
        while time.time() < end:
            media()
        recorder.terminate()
        recorder.wait()
        ws.send({"type": "player_stop"})
        time.sleep(0.5)
    found, length = breaks()
    if found == [] and length > 9:
        break
    print(f"  (felvétel {attempt + 1}: {length:.1f} s, törések: {found}; számhatárok: {BOUNDS}; terhelés: {os.getloadavg()[0]:.1f})")
check(found == [] and length > 9, f"a kimenet a két számhatáron át törés nélküli ({attempt + 1}. felvétel, {length:.1f} s)")

print("MINDEN OK" if fails == 0 else f"{fails} HIBA")
sys.exit(1 if fails else 0)
