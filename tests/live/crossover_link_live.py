#!/usr/bin/env python3
"""
A keresztváltó be- és kikapcsolása szóló zene mellett: a forrás mindkét csatornája bekötve marad-e. A multiout_live.sh
keretében fut:  tests/live/multiout_live.sh build python3 -I tests/live/crossover_link_live.py

A forrást egy másik felvevő is hallgatja, amely a DAC B monitorára is rá van kötve (mint egy képernyőfelvevő). PipeWire
1.6.2-n ilyenkor a fő kimenet újraépítésekor küldött Suspend parancs után a forrás jobb csatornájának összekötése paused
állapotban maradt, és a jobb csatorna a kikapcsolás után is néma volt. A pw-link ezt nem mutatja, csak a pw-dump.
"""
import array, json, math, os, signal, subprocess, sys, time, wave

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS               # noqa: E402

SR, SRC, REC, WORK = 48000, "aq_link_src", "aq_link_rec", os.environ["AQ_WORK"]
fails = 0


def check(ok, text):
    global fails
    fails += 0 if ok else 1
    print(f"  [{'OK' if ok else 'HIBA'}] {text}", flush=True)
    return ok


def make_source(path, seconds=90):
    """Szinuszpár (bal 200, jobb 300 Hz, −20 dBFS); a teljes próbánál hosszabb, hogy közben ne induljon újra a forrás."""
    block = array.array("h")
    for i in range(SR // 10):
        block.append(round(3277 * math.sin(2 * math.pi * 200 * i / SR)))
        block.append(round(3277 * math.sin(2 * math.pi * 300 * i / SR)))
    with wave.open(path, "wb") as w:
        w.setparams((2, 2, SR, 0, "NONE", ""))
        w.writeframes(block.tobytes() * (seconds * 10))


def links():
    """(kimenő csomópont, port, bejövő csomópont, port, állapot) minden összekötésre."""
    d = json.loads(subprocess.run(["pw-dump"], capture_output=True, text=True).stdout)
    p = {o["id"]: ((o.get("info") or {}).get("props") or {}) for o in d}
    out = []
    for o in d:
        if o.get("type", "").endswith(":Link") and o.get("info"):
            i = o["info"]
            out.append((p.get(i["output-node-id"], {}).get("node.name"), p.get(i["output-port-id"], {}).get("port.name"),
                        p.get(i["input-node-id"], {}).get("node.name"), p.get(i["input-port-id"], {}).get("port.name"), i.get("state")))
    return out


def source_links():
    return sorted((port, state) for a, port, b, _, state in links() if a == SRC and b == "aqulify_sink")


def levels():
    """A DAC A monitorának szintje csatornánként (dBFS RMS), az utolsó 0,2 s-ból."""
    path = os.path.join(WORK, "link_level.wav")
    p = subprocess.Popen(["pw-record", "--rate", str(SR), "--channels", "2", "--format", "s16", "--target", "dac_a", "-P",
                          "{ stream.capture.sink = true }", path], stdout=subprocess.DEVNULL)
    time.sleep(1.2)
    p.send_signal(signal.SIGINT)
    p.wait()
    with wave.open(path, "rb") as w:
        x = array.array("h", w.readframes(w.getnframes()))
    x = x[-2 * (SR // 5):]
    return [round(20 * math.log10(max(1e-12, math.sqrt(sum(v * v for v in x[c::2]) / max(1, len(x) // 2)) / 32768)), 1) for c in (0, 1)]


def main():
    if "--raw" not in subprocess.run(["pw-record", "--help"], capture_output=True, text=True).stdout:
        print("KIHAGYVA: ez a pw-record nem tud nyers felvételt (--raw), a másik felvevő nem köthető be")
        return 0
    ws = WS(int(os.environ["AQ_PORT"]))
    ws.send({"type": "hello", "client": "crossover_link_live"})
    ws.wait_type("state", limit=5000)
    tone = os.path.join(WORK, "link_tone.wav")
    make_source(tone)
    src = subprocess.Popen(["pw-play", "--latency", "1024", "--target", "aqulify_sink", "-P",
                            "{ node.name = %s node.dont-reconnect = true }" % SRC, tone])
    # Négy külön bemenet kell (a két forráscsatorna és a DAC B két monitora): ezt csak nyers kimenettel tudja a pw-record
    rec = subprocess.Popen(["pw-record", "-a", "--rate", str(SR), "--channels", "4", "--channel-map", "AUX0,AUX1,AUX2,AUX3",
                            "--format", "f32", "--latency", "1024", "--target", "0", "-P", "{ node.name = %s }" % REC, "-"],
                           stdout=subprocess.DEVNULL)
    try:
        want = [(src_port, f"{REC}:input_AUX{k}") for k, src_port in enumerate((f"{SRC}:output_FL", f"{SRC}:output_FR",
                                                                                "dac_b:monitor_FL", "dac_b:monitor_FR"))]
        end = time.time() + 10
        while time.time() < end and sum(b == REC for _, _, b, _, _ in links()) < 4:
            for a, b in want:
                subprocess.run(["pw-link", a, b], capture_output=True)
            time.sleep(0.25)
        if not check(sum(b == REC for _, _, b, _, _ in links()) == 4, "a másik felvevő be van kötve"):
            return 1
        time.sleep(1)
        check(src.poll() is None, "a forrás szól")
        lv = levels()
        if not check(min(lv) > -30, f"kiindulás: mindkét csatorna szól {lv}"):
            return 1
        for i in range(3):
            for name, on, mode in (("zónák", True, "zones"), ("keresztváltó be", True, "crossover"), ("ki", False, "crossover")):
                ws.send({"type": "set_multiout", "enabled": on, "mode": mode, "slope": 24, "crossovers": [1000],
                         "outputs": [{"band": 0}, {"sink": "dac_b", "band": 1}]})
                time.sleep(2)
                sl, lv = source_links(), levels()
                check(len(sl) == 2 and all(st == "active" for _, st in sl) and min(lv) > -30,
                      f"{i + 1}. kör, {name}: DAC A {lv} dBFS, a forrás összekötései {sl}")
    finally:
        for p in (src, rec):
            p.send_signal(signal.SIGTERM)
            p.wait()
        ws.s.close()
    print("\n%s (%d hiba)" % ("SIKERTELEN" if fails else "MINDEN ÉLŐ TESZT SIKERES", fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
