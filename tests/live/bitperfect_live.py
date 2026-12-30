#!/usr/bin/env python3
"""
A „Bitpontos” jelzés (status.path.transparent) élő tesztje valódi motorral, átlátszó lánccal.
Indítás: AQ_ENGINE_PORT=<saját port> tests/live/multiout_live.sh <build> python3 -I tests/live/bitperfect_live.py

A 32 bites egész és a 64 bites lebegőpontos fájl mintája már a dekódoláskor 32 bites lebegőpontosra kerekedik: ott a jelzés
hamis, a DSP-é (dspTransparent) igaz marad. 16 és 24 bites egész, 32 bites lebegőpontos fájlnál, és leállítás után igaz.
ReplayGain mellett csak akkor hamis, ha a szám erősítése nem 0 dB.
"""
import os, random, struct, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS, aq_port  # noqa: E402

PORT = aq_port()
WORK = os.environ.get("AQ_WORK", "/tmp")
SR, SECONDS = 48000, 6
fails = 0


def check(ok, text):
    global fails
    print(("  [OK]   " if ok else "  [HIBA] ") + text, flush=True)
    if not ok:
        fails += 1


def wav(name, tag, bits, pack):
    rnd = random.Random(bits)
    data = b"".join(pack(rnd.uniform(-0.1, 0.1)) for _ in range(SR * SECONDS * 2))
    frame = bits // 4
    with open(os.path.join(root, name + ".wav"), "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " +
                struct.pack("<IHHIIHH", 16, tag, 2, SR, SR * frame, frame, bits) + b"data" + struct.pack("<I", len(data)) + data)


def flac(name, gain=None):
    """16 bites sztereó csend (állandó alkeretek), 20 s; gain: REPLAYGAIN_TRACK_GAIN dB-ben."""
    def crc(data, bits, poly):
        c = 0
        for b in data:
            c ^= b << (bits - 8)
            for _ in range(8):
                c = ((c << 1) ^ (poly if c >> (bits - 1) else 0)) & ((1 << bits) - 1)
        return c.to_bytes(bits // 8, "big")

    tags = [] if gain is None else [f"REPLAYGAIN_TRACK_GAIN={gain:.2f} dB".encode()]
    vc = struct.pack("<II", 0, len(tags)) + b"".join(struct.pack("<I", len(t)) + t for t in tags)
    blocks = 20 * SR // 9600
    info = struct.pack(">HH", 9600, 9600) + bytes(6) + ((SR << 44) | (1 << 41) | (15 << 36) | (blocks * 9600)).to_bytes(8, "big") + bytes(16)
    out = b"fLaC\x00" + len(info).to_bytes(3, "big") + info + b"\x84" + len(vc).to_bytes(3, "big") + vc
    for n in range(blocks):
        h = b"\xff\xf8\x70\x18" + bytes([n]) + struct.pack(">H", 9599)
        h += crc(h, 8, 0x07) + bytes(6)   # két állandó (0) alkeret: fejléc és 16 bites érték
        out += h + crc(h, 16, 0x8005)
    with open(os.path.join(root, name + ".flac"), "wb") as f:
        f.write(out)


root = os.path.join(WORK, "zene")
os.makedirs(root)
wav("egesz16", 1, 16, lambda v: struct.pack("<h", int(v * 32767)))
wav("egesz24", 1, 24, lambda v: struct.pack("<i", int(v * 8388607))[:3])
wav("lebego32", 3, 32, lambda v: struct.pack("<f", v))
wav("egesz32", 1, 32, lambda v: struct.pack("<i", int(v * 2147483647)))
wav("lebego64", 3, 64, lambda v: struct.pack("<d", v))
flac("rg_minusz6", -6.0)
flac("rg_nulla", 0.0)
flac("rg_nincs")

ws = WS(PORT)
ws.send({"type": "hello", "client": "bitperfect_live"})
ws.send({"type": "subscribe", "spectrum": 0})


def ask(msg, answer):
    ws.send(msg)
    return ws.wait_type(answer, limit=4000) or {}


def until(pred, sec=8):
    end = time.time() + sec
    st = {}
    while time.time() < end:
        st = ws.wait_type("status", limit=4000) or {}
        if pred(st):
            break
    return st


ask({"type": "library_set_roots", "roots": [root]}, "library")
tracks = []
for _ in range(100):
    folder = ask({"type": "library_folder", "id": ""}, "library_folder")
    if folder.get("folders"):
        folder = ask({"type": "library_folder", "id": folder["folders"][0]["id"]}, "library_folder")
    tracks = folder.get("tracks") or []
    if len(tracks) == 8:
        break
    time.sleep(0.1)
ids = {t["title"]: t["id"] for t in tracks}
check(len(ids) == 8, f"a zenetárban a nyolc fájl ({sorted(ids)})")

for name, bits, exact in (("egesz16", 16, True), ("egesz32", 32, False), ("egesz24", 24, True), ("lebego64", 64, False), ("lebego32", 32, True)):
    ws.send({"type": "queue_play", "source": "tracks", "ids": [ids.get(name, "")]})
    st = until(lambda s: (s.get("media") or {}).get("title") == name and s["media"].get("playing") and s.get("path", {}).get("playerRate") == SR)
    path, fmt = st.get("path", {}), (st.get("media") or {}).get("fmt") or {}
    check(fmt.get("bits") == bits and path.get("transparent") is exact and path.get("dspTransparent") is True,
          f"{name}: fmt.bits = {fmt.get('bits')}, bitpontos = {path.get('transparent')} (várt: {exact}), DSP átlátszó = {path.get('dspTransparent')}")

for mode, name, gain, exact in (("track", "rg_minusz6", -6.0, False), ("track", "rg_nulla", 0.0, True), ("track", "rg_nincs", 0.0, True),
                                ("off", "rg_minusz6", 0.0, True)):
    ws.send({"type": "set_audio_opts", "opts": {"replayGain": mode}})
    ws.send({"type": "queue_play", "source": "tracks", "ids": [ids.get(name, "")]})
    st = until(lambda s: (s.get("media") or {}).get("title") == name and s["media"].get("playing") and s.get("path", {}).get("playerRate") == SR
               and abs(s["path"].get("playerGain", 99) - gain) < 0.02)
    path = st.get("path", {})
    check(abs(path.get("playerGain", 99) - gain) < 0.02 and path.get("transparent") is exact and path.get("dspTransparent") is True,
          f"ReplayGain {mode}, {name}: erősítés {path.get('playerGain')} dB, bitpontos = {path.get('transparent')} (várt: {exact})")

ws.send({"type": "queue_play", "source": "tracks", "ids": [ids.get("egesz32", "")]})
until(lambda s: (s.get("media") or {}).get("title") == "egesz32" and s.get("path", {}).get("playerRate") == SR)
ws.send({"type": "media", "action": "stop"})
st = until(lambda s: s.get("path", {}).get("playerRate") == 0)
check(st.get("path", {}).get("playerRate") == 0 and st["path"].get("transparent") is True, "leállítás után a jelzés a többi hangé: igaz")

print("BITPONTOS JELZÉS:", "RENDBEN" if fails == 0 else f"{fails} HIBA")
sys.exit(1 if fails else 0)