#!/usr/bin/env python3
"""
Filmek a Zenetárban, élő motorral, utánzott felülettel (képet nem játszik).
Indítás: AQ_ENGINE_PORT=<saját port> tests/live/multiout_live.sh <build> python3 -I tests/live/library_videos_live.py

Ellenőrzi: a mai kérések válasza bájtra ugyanaz; a filmek száma és listája csak külön kérésre jön; távolról csak a rendszergazda
jogú eszköz látja és indítja őket; útvonalat csak a helyi kulccsal azonosított felület kap; a film cím nélkül marad a naplóban.
Mérés: a bejárás ideje több ezer filmmel.
"""
import json, os, struct, sys, threading, time, wave

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS, aq_port  # noqa: E402

PORT, WORK, RPORT = aq_port(), os.environ.get("AQ_WORK", "/tmp"), 28931
fails = 0


def check(ok, text):
    global fails
    print(("  [OK]   " if ok else "  [HIBA] ") + text, flush=True)
    fails += 0 if ok else 1


def until(pred, sec=8.0):
    end = time.monotonic() + sec
    while time.monotonic() < end:
        if pred():
            return True
        time.sleep(0.02)
    return bool(pred())


class Client(threading.Thread):
    def __init__(self, path="/", port=PORT):
        super().__init__(daemon=True)
        self.ws, self.got = WS(port, path), []   # (típus, nyers szöveg, üzenet)
        self.send(type="hello", client="library_videos_live")
        self.send(type="subscribe", spectrum=0)
        self.start()

    def send(self, **m):
        self.ws.send(m)

    def run(self):
        try:
            while True:
                op, body = self.ws.recv()
                if op == 1:
                    m = json.loads(body)
                    self.got.append((m.get("type"), body.decode() if isinstance(body, bytes) else body, m))
                    if m.get("type") == "video_open":
                        ev = lambda **e: self.send(type="video_event", token=m["token"], **e)
                        ev(event="loaded", duration=600, width=1280, height=720, fps=24, vcodec="h264", tracks=[{"id": 1, "kind": "audio", "lang": "hu", "title": "Titkos sáv", "codec": "aac", "channels": 2}],
                           chapters=[{"t": 0, "title": "Titkos kezdet"}, {"t": 60, "title": "Titkos vég"}])
                        ev(event="position", position=0, playing=True)
        except (EOFError, OSError):
            pass

    def last(self, kind):
        return next((m for k, _, m in reversed(self.got) if k == kind), None)

    def ask(self, kind, sec=8.0, raw=False, **msg):
        """Kérés, és az utána érkező első ilyen típusú válasz (None: nem jött)."""
        n = len(self.got)
        self.send(**msg)
        until(lambda: any(k == kind for k, _, _ in self.got[n:]), sec)
        return next((t if raw else m for k, t, m in self.got[n:] if k == kind), None)


def song(path, sec=0.05):
    with wave.open(path, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(8000); w.writeframes(struct.pack("<h", 500) * int(8000 * sec))


def touch(*parts):
    path = os.path.join(*parts)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"x")
    return path


def scan(c):
    """Újrabejárás; a végéig eltelt idő (s)."""
    rev, t = c.ask("library", type="library_info")["rev"], time.monotonic()
    c.send(type="library_rescan")
    while True:
        i = c.ask("library", type="library_info")
        if i["rev"] != rev and not i["scanning"]:
            return time.monotonic() - t
        time.sleep(0.02)


def folders(c, **extra):
    """A gyökér és minden elérhető mappa nyers válasza."""
    out, todo = [], [""]
    while todo:
        raw = c.ask("library_folder", raw=True, type="library_folder", id=todo.pop(0), **extra)
        out.append(raw)
        todo += [f["id"] for f in json.loads(raw)["folders"]]
    return out


with open(os.path.join(os.environ["XDG_CONFIG_HOME"], "aqulify", "bridge.key")) as f:
    KEY = f.read().strip()
root = os.path.join(WORK, "tar")
for i in range(2000):
    os.makedirs(os.path.join(root, "Zene", "%02d" % (i % 40)), exist_ok=True)
    song(os.path.join(root, "Zene", "%02d" % (i % 40), "szam%04d.wav" % i))

print("[1] A mai válaszok")
c = Client()
until(lambda: c.last("state"))
c.send(type="library_set_roots", roots=[root])
until(lambda: (lambda i: i and not i["scanning"] and i["tracks"] == 2000)(c.ask("library", type="library_info")), 60)
rescan = scan(c)
before = folders(c)
film = touch(root, "Zene", "00", "Titkos cím.mkv")
touch(root, "Zene", "00", "Titkos masik.MP4")
touch(root, "Filmek", "Régi", "Titkos harmadik.webm")
with open(os.fsencode(os.path.join(root, "Zene", "00", "hibas")) + b"\xff.mkv", "wb") as f:   # hibás kódolású név: kimarad
    f.write(b"x")
scan(c)
check(folders(c) == before and '"videos"' not in "".join(before), "a külön kérés nélküli válasz bájtra ugyanaz, a csak filmes mappa nem látszik (%d válasz)" % len(before))

print("[2] Filmek külön kérésre")
top = c.ask("library_folder", type="library_folder", id=json.loads(before[0])["folders"][0]["id"], videos=True)
by = {f["name"]: f for f in top["folders"]}
check(by["Zene"]["videos"] == 2 and "videoIds" not in by["Zene"] and by["Filmek"]["tracks"] == 0 and by["Filmek"]["videos"] == 1 and len(by["Filmek"]["videoIds"]) == 1,
      "a mappáknál a filmek száma; a csak filmes mappánál a kis képekhez azonosító")
zene = c.ask("library_folder", type="library_folder", id=by["Zene"]["id"], videos=True)
zero = c.ask("library_folder", type="library_folder", id=next(f["id"] for f in zene["folders"] if f["name"] == "00"), videos=True)
check([v["title"] for v in zero["videos"]] == ["Titkos cím", "Titkos masik"] and zero["videos"][0]["duration"] == 0 and len(zero["tracks"]) == 50,
      "a megnyitott mappa filmjei név szerint, a számok mellett")
check(c.ask("library", type="library_info").get("videos") == 3, "az összes film száma")
vid, harmadik = zero["videos"][0]["id"], by["Filmek"]["videoIds"][0]
check(root not in json.dumps([top, zene, zero]), "útvonal nincs a válaszokban")

print("[3] Útvonal csak a kulcsos saját ablaknak")
h = Client("/?key=" + KEY)
until(lambda: h.last("state"))
check(h.ask("video_paths", 1.0, type="video_paths", ids=[vid]) is None, "bejelentkezés előtt a kulcsos kapcsolat sem kap választ")
h.send(type="video_host", ready=True, mpv="proba", decoders=["h264"], screens=[])
until(lambda: (h.last("video_state") or {}).get("ready"))
got = h.ask("video_paths", type="video_paths", ids=[vid, "v_nincs", harmadik])
check(got and [x["id"] for x in got["items"]] == [vid, harmadik] and got["items"][0]["path"] == film, "a saját ablak megkapja, az ismeretlen azonosító kimarad")
check(c.ask("video_paths", 1.0, type="video_paths", ids=[vid]) is None, "a kulcs nélküli helyi kapcsolat nem kap választ")

print("[4] Távolról: vendég és rendszergazda")
c.send(type="set_remote", enabled=True, port=RPORT)
until(lambda: any(k == "remote" and len(str(m.get("code", ""))) == 6 for k, _, m in c.got))
r = next(m for k, _, m in reversed(c.got) if k == "remote" and len(str(m.get("code", ""))) == 6)
p = Client("/?pair=%s&client=aqulify_remote&name=Teszt&app=%s" % (r["code"], "ab" * 16), port=r.get("port", RPORT))
until(lambda: p.last("paired") and p.last("state"))
check(folders(p, videos=True) == before and "videos" not in p.ask("library", type="library_info"), "a vendég a külön kérésre is a mai választ kapja, szám, cím és azonosító nélkül")
check((p.ask("queue_result", type="queue_play", source="videos", ids=[vid]) or {}).get("error") == "remote" and not h.last("video_open"), "a vendég nem indíthatja")
dev = p.last("paired")["id"]
c.send(type="remote_set_admin", id=dev, admin=True)
until(lambda: any(k == "machine" and m.get("admin") is True for k, _, m in p.got))
adm = p.ask("library_folder", type="library_folder", id=top["id"], videos=True)
check(adm == top and p.ask("library", type="library_info").get("videos") == 3, "a rendszergazda ugyanazt látja, mint a saját gép")
check(p.ask("video_paths", 1.0, type="video_paths", ids=[vid]) is None and root not in json.dumps([m for k, _, m in p.got if k != "library"]), "útvonalat a rendszergazda sem kap")
check((c.ask("video_list", type="video_list") or {}).get("items") == [], "a kérésektől semmi nem került a megnyitott filmek közé")
p.send(type="queue_play", source="videos", ids=[vid])
check(until(lambda: h.last("video_open")) and h.last("video_open")["path"] == film, "a rendszergazda távolról elindítja")
until(lambda: (c.ask("video_list", type="video_list") or {}).get("items"))
now = lambda x: ((x.last("status") or {}).get("media") or {})
playing = lambda x: until(lambda: now(x).get("kind") == "video" and (x.last("video_state") or {}).get("chapters"))
check(playing(p) and now(p)["title"] == "Titkos cím" and p.last("video_state")["title"] == "Titkos cím", "a rendszergazda telefonján a szóló film címe látszik")
items = c.last("video_list")["items"]
check(p.ask("video_list", type="video_list")["items"] == items, "a megnyitott filmek listáját a rendszergazda is látja")
c.send(type="remote_set_admin", id=dev, admin=False)
until(lambda: any(k == "machine" and m.get("admin") is False for k, _, m in p.got))
until(lambda: now(p).get("title") == "Film" and p.last("video_state")["title"] == "Film", 4)
st = p.last("video_state")
check(now(p).get("title") == "Film" and st["title"] == "Film" and "Titkos" not in json.dumps([st, now(p)]) and [x["t"] for x in st["chapters"]] == [0, 60] and len(st["tracks"]) == 1,
      "a jog elvétele után a vendég a szóló film, a fejezetek és a sávok címét sem kapja meg, a többit igen")
c.send(type="remote_new_code")
time.sleep(0.3)
code = next(m["code"] for k, _, m in reversed(c.got) if k == "remote" and len(str(m.get("code", ""))) == 6)
g = Client("/?pair=%s&client=aqulify_remote&name=Masik&app=%s" % (code, "cd" * 16), port=r.get("port", RPORT))
until(lambda: g.last("video_state") and g.last("status"))
check(bool(g.last("video_state")) and g.last("video_state")["status"] == "playing" and "Titkos" not in "".join(t for _, t, _ in g.got), "az újonnan csatlakozó vendég egyetlen üzenetben sem kap filmcímet")
g.ws.s.close()
check(now(c)["title"] == "Titkos cím" and c.last("video_state")["title"] == "Titkos cím", "a gép felülete közben mindent lát")
check(p.ask("video_list", type="video_list") == {"type": "video_list", "items": [], "error": "remote"} and
      (p.ask("queue_result", type="queue_play", source="videos", ids=[vid]) or {}).get("error") == "remote", "a vendég a már megnyitott filmeket sem látja, és nem indíthatja")
check(len(items) == 1 and items[0]["id"] == vid, "elindulás után, és csak az, ott van a megnyitott filmek között")
c.send(type="queue_clear")

print("[4b] Listák filmmel, a filmek egyben")
caps = c.last("state").get("caps") or []
check("playlist_edit" in caps and "films" in caps, "a motor jelzi az új képességeket")
mappa = next(f["id"] for f in zene["folders"] if f["name"] == "00")
brief = c.ask("playlist_result", type="playlist_create", name="Este", brief=True,
              sources=[{"source": "folder", "id": by["Filmek"]["id"], "deep": True, "films": True}, {"source": "folder", "id": mappa, "films": True}])
check(brief and brief["ok"] and brief["count"] == 53, "két mappa egy üzenetben, almappával és filmekkel (%s elem)" % (brief or {}).get("count"))
pid = brief["id"]
mine, theirs = (x.ask("playlist", type="playlist_get", id=pid) for x in (c, p))
hidden = [i for i, x in enumerate(theirs["items"]) if x["title"] == "Film"]
check([x["title"] for x in mine["items"]][0] == "Titkos harmadik" and hidden == [i for i, x in enumerate(mine["items"]) if x.get("kind") == "video"] and len(hidden) == 3 and
      "Titkos" not in json.dumps(theirs), "a vendég ugyanazokon a helyeken „Film”-et lát")
after = c.ask("playlist", type="playlist_remove", id=pid, indices=[0, 1, 2], rev=mine["rev"])
stale = c.ask("playlist_result", type="playlist_remove", id=pid, indices=[0], rev=mine["rev"])
back = c.ask("playlist", type="playlist_undo", id=pid, step=after["undo"]["step"])
check(len(after["items"]) == 50 and stale["error"] == "changed" and back["items"] == mine["items"], "törlés, elavult kérés elutasítása, visszavonás")
moved = c.ask("playlist", type="playlist_move", id=pid, indices=[0, 52], before=10, rev=back["rev"])
check([x["id"] for x in moved["items"]][9:11] == [mine["items"][0]["id"], mine["items"][52]["id"]], "két elem mozgatása egyszerre")
q = p.ask("queue", type="queue_load", source="playlist", id=pid)
check(len(q["items"]) == 50, "a vendég a listát a filmek nélkül kapja a sorba")
c.ask("queue", type="queue_load", source="playlist", id=pid)
check("Titkos" not in json.dumps(p.ask("queue", type="queue_get")) and "Titkos" in json.dumps(c.ask("queue", type="queue_get")), "a sorban lévő filmek címét csak a saját gép kapja meg")
films = c.ask("library_films", type="library_films", offset=0, limit=100)
check(films["total"] == 3 and next(x for x in films["items"] if x["id"] == vid)["recent"] == 1 and (p.ask("library_error", type="library_films") or {}).get("error") == "remote", "a filmek listája; a vendégnek nem jár")
rev = lambda: ((c.last("status") or {}).get("library") or {}).get("films")
until(lambda: rev() is not None)
was = rev()
c.ask("library_films_watched", type="library_films_watched", ids=[harmadik], on=True)
check(until(lambda: rev() != was) and next(x for x in c.ask("library_films", type="library_films")["items"] if x["id"] == harmadik)["watched"], "a „megnézve” jelölés, az állapotüzenet jelzi")
c.ask("playlists", type="playlist_delete", id=pid)
c.send(type="queue_clear")

print("[5] A bejárás ideje")
for i in range(5000):
    touch(root, "Sok", "%02d" % (i % 50), "Titkos %04d.mkv" % i)
many = scan(c)
check(c.ask("library", type="library_info").get("videos") == 5003, "5003 film felvéve")
print("  2000 szám: %.2f s, ugyanez és még 5000 film: %.2f s" % (rescan, many))
check(many < rescan + 1.5, "a bejárás nem nő érezhetően")
with open(os.path.join(WORK, "engine.log"), errors="replace") as f:
    check("Titkos" not in f.read(), "a motor naplójában nincs filmcím")

print("[6] Telefonos szám a listában: elérhető, amíg a telefon csatlakozik")
pl = c.ask("playlist", type="playlist_create", name="Proba")["id"]
c.ask("playlist", type="playlist_add", id=pl, source="phone_track", track_id="p_0123456789abcdef", title="Telefonos", artist="E", album="A")
there = c.ask("playlist", type="playlist_get", id=pl)["items"]
p.ws.s.close()
gone = until(lambda: not c.ask("playlist", type="playlist_get", id=pl)["items"][0]["available"])
check(len(there) == 1 and there[0]["available"] is True and gone, "csatlakozva elérhető, lekapcsolódás után nem")
c.send(type="set_remote", enabled=False)
time.sleep(0.3)
print("SIKERTELEN (%d)" % fails if fails else "MINDEN SIKERES")
sys.exit(1 if fails else 0)
