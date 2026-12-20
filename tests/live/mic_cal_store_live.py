#!/usr/bin/env python3
"""A mikrofon-kalibrációtár (K2/1) élő próbája egy elszigetelt motoron.

Használat: AQ_PORT=<saját port> python3 -I mic_cal_store_live.py <kalibrációs fájl>
(a tests/live/multiout_live.sh kereten át indul: a keret adja az elszigetelt PipeWire-t, a null-kimeneteket és a motort).

Lépések: hello -> state.caps (az új motor válaszol-e) -> mic_cal_put -> mic_cal_list -> mic_cal_bind -> mic_cal_get ->
elavult rev (conflict) -> start_measurement cal_id-vel (a null-kimenetre, némán) -> measurement_result cal_* mezői ->
a bemenet kötése alapján indított mérés -> cal_points az elsőbb.
"""
import json, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wsclient import WS, aq_port  # noqa: E402

fails = []


def check(cond, what):
    print(("  [OK]   " if cond else "  [HIBA] ") + what)
    if not cond:
        fails.append(what)


def wait_any(ws, types, limit=4000):
    """Az első olyan üzenet, aminek a típusa a megadottak egyike (a többit eldobja)."""
    for _ in range(limit):
        op, p = ws.recv()
        if op != 1:
            continue
        try:
            m = json.loads(p)
        except Exception:
            continue
        if m.get("type") in types:
            return m
    return None


port = aq_port()
cal_path = sys.argv[1]
with open(cal_path, "r", encoding="utf-8", errors="replace") as f:
    cal_text = f.read()

ws = WS(port)
ws.send({"type": "hello", "client": "mic_cal_store_live"})
st = wait_any(ws, ("state",), 5000)
caps = (st or {}).get("caps", [])
print("a motor caps mezője: %d elem; mic_cal_store: %s" % (len(caps), "mic_cal_store" in caps))
check("mic_cal_store" in caps, "state.caps tartalmazza a mic_cal_store-t (az új, saját motor válaszol)")

ws.send({"type": "mic_cal_list"})
l0 = wait_any(ws, ("mic_cal_list", "mic_cal_error"))
check(l0 and l0["type"] == "mic_cal_list" and l0["rev"] == 0 and l0["items"] == [], "üres tár: rev 0, nincs elem")

ws.send({"type": "mic_cal_put", "file_name": "ProbaMikrofon 90deg.txt", "text": cal_text})
saved = wait_any(ws, ("mic_cal_saved", "mic_cal_error"))
check(saved and saved["type"] == "mic_cal_saved" and not saved["dup"] and saved["rev"] == 1 and len(saved["id"]) == 64,
      "mic_cal_put -> mic_cal_saved (új rekord, rev 1): %s" % json.dumps(saved)[:140])
cal_id = saved["id"]
l1 = wait_any(ws, ("mic_cal_list",))
check(l1 and len(l1["items"]) == 1 and l1["items"][0]["id"] == cal_id and l1["items"][0]["angle"] == 90,
      "a szórt mic_cal_list tartalmazza a rekordot (szög 90)")

ws.send({"type": "mic_cal_put", "file_name": "ujra.txt", "text": cal_text})
dup = wait_any(ws, ("mic_cal_saved", "mic_cal_error"))
check(dup and dup["type"] == "mic_cal_saved" and dup["dup"] and dup["id"] == cal_id and dup["rev"] == 1, "azonos tartalom: dup, a rev nem lép")

mic_key = "pc:dac_a"
ws.send({"type": "mic_cal_bind", "mic_key": mic_key, "cal_id": cal_id, "base_rev": 1})
l2 = wait_any(ws, ("mic_cal_list", "mic_cal_error"))
check(l2 and l2["type"] == "mic_cal_list" and l2["rev"] == 2 and
      any(b["mic_key"] == mic_key and b["cal_id"] == cal_id for b in l2["bindings"]), "mic_cal_bind: kötés létrejött, rev 2")

ws.send({"type": "mic_cal_get", "id": cal_id})
g = wait_any(ws, ("mic_cal", "mic_cal_error"))
check(g and g["type"] == "mic_cal" and g["id"] == cal_id and len(g["points"]) >= 3 and g["serial"] is not None, "mic_cal_get: a pontok és a SERNO megjön (%s pont)" % (len(g["points"]) if g else "?"))

ws.send({"type": "mic_cal_bind", "mic_key": "pc:masik", "cal_id": cal_id, "base_rev": 1})
c = wait_any(ws, ("mic_cal_error",))
c2 = wait_any(ws, ("mic_cal_list",))
check(c and c["error"] == "conflict" and c2 and c2["rev"] == 2 and not any(b["mic_key"] == "pc:masik" for b in c2["bindings"]),
      "elavult base_rev: conflict + friss lista, a kötés nem jött létre")

ws.send({"type": "mic_cal_put", "file_name": "../kiut.txt", "text": cal_text})
bad = wait_any(ws, ("mic_cal_saved", "mic_cal_error"))
check(bad and bad["type"] == "mic_cal_error" and bad["error"] == "invalid", "'..' a fájlnévben: invalid")


def measure(extra, label, expect_cal):
    msg = {"type": "start_measurement", "channel": "left", "duration": 0.5, "level_db": -30, "input_device": "dac_a"}
    msg.update(extra)
    ws.send(msg)
    r = wait_any(ws, ("measurement_result", "measurement_error"), 20000)
    print("   %s -> %s" % (label, (json.dumps({k: r[k] for k in r if k.startswith("cal_") or k in ("type", "error", "message")}) if r else "nincs válasz")[:240]))
    return r


r1 = measure({"cal_id": cal_id}, "cal_id", True)
if r1 and r1["type"] == "measurement_error":
    print("   a mérés a null-kimeneten nem futott le (%s): a cal_* mezők végig-ellenőrzése nem lehetséges" % r1.get("error"))
    check(False, "a cal_id-s mérés lefut a null-kimeneten")
else:
    check(r1 and r1.get("cal_id") == cal_id and r1.get("cal_angle") == 90 and r1.get("cal_file") == "ProbaMikrofon 90deg.txt",
          "cal_id-s mérés: measurement_result cal_id / cal_file / cal_angle 90")
    r2 = measure({}, "kötés a bemenet szerint", True)
    check(r2 and r2.get("cal_id") == cal_id, "kötés nélküli cal_id esetén a pc:dac_a kötés érvényesül")
    r3 = measure({"cal_id": cal_id, "cal_points": [{"freq": 20, "db": 0.1}, {"freq": 1000, "db": 0}, {"freq": 20000, "db": 0.2}]}, "cal_points elsőbb", False)
    check(r3 and r3["type"] == "measurement_result" and "cal_id" not in r3, "cal_points az elsőbb: nincs cal_* az eredményben")
    r4 = measure({"cal_id": "e" * 64}, "ismeretlen cal_id", False)
    check(r4 and r4["type"] == "measurement_error" and r4.get("error") == "INVALID_CAL", "ismeretlen cal_id: INVALID_CAL")

ws.send({"type": "mic_cal_delete", "id": cal_id, "base_rev": 2})
d = wait_any(ws, ("mic_cal_list", "mic_cal_error"))
check(d and d["type"] == "mic_cal_list" and d["items"] == [] and d["bindings"] == [] and d["rev"] == 3, "mic_cal_delete: a rekord és a kötése is megszűnt, rev 3")

print("SIKER" if not fails else "HIBA: %d ellenőrzés nem sikerült" % len(fails))
sys.exit(1 if fails else 0)
