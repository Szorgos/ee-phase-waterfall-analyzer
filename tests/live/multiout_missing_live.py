#!/usr/bin/env python3
"""
Több kimenet, hiányzó céleszköz és sávcsere, élő teszt valódi PipeWire-gráfon (H3, H4). A multiout_live.sh keretében fut:
  tests/live/multiout_live.sh build python3 -I tests/live/multiout_missing_live.py

1. Keresztváltó 500 Hz-en: DAC A a mély, DAC D a magas sáv; sávcsere után a két kimenet szintje felcserélődik.
2. A motor úgy indul újra a mentett beállítással, hogy a DAC D hiányzik: a 2. kimenet néma, és semmihez nem kötődik
   (a fő kimenetre sem); a felület állapotában a céleszköz megmarad.
3. A DAC D megjelenik, eltűnik, majd visszajön: mindig csak a saját kimenete szól rajta.
"""
import os, signal, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS, aq_port  # noqa: E402
import multiout_live as ml        # noqa: E402

PORT = aq_port()
WORK = os.environ["AQ_WORK"]
ZONE = "aqulify_sink_zone2_output"


def links_of(node):
    """A csomópont kimenő kapcsolatai: a cél csomópontok neve, rendezve."""
    out, cur = set(), ""
    for l in subprocess.run(["pw-link", "-l"], capture_output=True, text=True).stdout.splitlines():
        if not l.startswith(" "):
            cur = l.split(":")[0]
        elif "|->" in l and cur == node:
            out.add(l.split("|->")[1].strip().split(":")[0])
    return sorted(out)


def wait_links(want, timeout=8.0):
    """Állapotra vár: a 2. kimenet kapcsolatai a vártak-e (terhelt gépen tovább tarthat)."""
    end = time.time() + timeout
    while links_of(ZONE) != want and time.time() < end:
        time.sleep(0.2)
    time.sleep(0.8)   # ha utána máshová is kötne, az is látszódjon
    return links_of(ZONE)


def plug():
    return subprocess.run(["pactl", "load-module", "module-null-sink", "sink_name=dac_d"],
                          capture_output=True, text=True).stdout.strip()


def unplug(mod):
    subprocess.run(["pactl", "unload-module", mod])


def record(name, tone):
    """DAC A és DAC D szintje (100 Hz és 4 kHz), közben a teszthang szól."""
    files = [(s, os.path.join(WORK, f"{name}_{s}.wav")) for s in ("dac_a", "dac_d")]
    rec = [subprocess.Popen(["pw-record", "--target", s, "-P", "{ stream.capture.sink = true }", "--rate", "48000",
                             "--channels", "2", "--format", "s16", f]) for s, f in files]
    time.sleep(0.8)
    subprocess.run(["pw-play", "--target", "aqulify_sink", tone], check=True)
    time.sleep(0.3)
    for r in rec:
        r.terminate()
        r.wait()
    return [ml.levels(f, [100, 4000])[0] for _, f in files]


def fmt(a, d):
    return f"DAC A 100 Hz {a[100]:.1f} / 4 kHz {a[4000]:.1f} | DAC D 100 Hz {d[100]:.1f} / 4 kHz {d[4000]:.1f} dBFS"


def low(x):
    return abs(x[100] + 12) < 0.3 and x[4000] < -55


def high(x):
    return abs(x[4000] + 12) < 0.3 and x[100] < -55


def restart_without(mod):
    """A keret motorja leáll, a DAC D megszűnik, majd a motor a mentett beállítással újraindul (a folyamat a visszatérés)."""
    pid = int(os.environ["AQ_ENGINE_PID"])
    exe = os.readlink(f"/proc/{pid}/exe")
    os.kill(pid, signal.SIGTERM)
    for _ in range(100):
        if not os.path.exists(f"/proc/{pid}") or open(f"/proc/{pid}/stat").read().rsplit(")", 1)[1].split()[0] == "Z":
            break
        time.sleep(0.1)
    unplug(mod)
    time.sleep(0.5)
    sinks = subprocess.run(["pactl", "list", "short", "sinks"], capture_output=True, text=True).stdout
    ml.check("dac_d" not in sinks, "a DAC D nincs jelen a motor indulásakor")
    log = open(os.path.join(WORK, "engine_restarted.log"), "wb")
    return subprocess.Popen([exe, "--port", str(PORT)], stdout=log, stderr=subprocess.STDOUT)


def main():
    tone = os.path.join(WORK, "tone.wav")
    ml.tone(tone)
    mod = plug()
    time.sleep(1.0)
    ws = WS(PORT)
    ws.send({"type": "hello", "client": "multiout_missing_live"})
    ws.send({"type": "subscribe", "spectrum": 0})
    xo = lambda b1, b2: {"type": "set_multiout", "enabled": True, "mode": "crossover", "slope": 24, "crossovers": [500],
                         "outputs": [{"band": b1}, {"sink": "dac_d", "band": b2}]}

    print("[1] Sávcsere futás közben (H3)")
    ws.send(xo(0, 1))
    ml.check(wait_links(["dac_d"]) == ["dac_d"], f"a 2. kimenet a DAC D-re kötődött: {links_of(ZONE)}")
    a, d = record("alap", tone)
    ml.check(low(a) and high(d), "mély: DAC A, magas: DAC D. " + fmt(a, d))
    ws.send(xo(1, 0))
    time.sleep(0.5)
    a, d = record("csere", tone)
    ml.check(high(a) and low(d), "csere után magas: DAC A, mély: DAC D. " + fmt(a, d))
    ws.send(xo(0, 1))
    time.sleep(0.5)

    print("[2] Újraindítás a mentett beállítással, a DAC D hiányzik (H4)")
    ws.send({"type": "restore_mode", "mode": "always", "parts": {"chain": False, "multi": True, "audio": False}})
    time.sleep(1.5)
    ws.s.close()
    eng = None
    try:
        eng = restart_without(mod)
        time.sleep(4.0)
        ml.check(links_of(ZONE) == [], f"a 2. kimenetnek nincs kapcsolata: {links_of(ZONE)}")
        a, _ = record("hianyzik", tone)
        ml.check(low(a), f"a DAC A-n csak a mély sáv szól: 100 Hz {a[100]:.1f} / 4 kHz {a[4000]:.1f} dBFS")
        st = ml.fresh_status(None)
        ml.check(st.get("enabled") is True and st["outputs"][1]["sink"] == "dac_d" and st["zones"][0]["streaming"] is False,
                 "az állapot: bekapcsolva, a 2. kimenet célja a DAC D, nem szól")
        # Beállítás-módosítás hiányzó eszköz mellett: a cél megmarad
        ws = WS(PORT)
        ws.send({"type": "hello", "client": "multiout_missing_live"})
        ws.send({"type": "subscribe", "spectrum": 0})
        ws.send(xo(0, 1))
        time.sleep(0.5)
        ml.check(ml.fresh_status(None)["outputs"][1]["sink"] == "dac_d", "a beállítás módosítása a hiányzó célt nem törli")

        print("[3] Az eszköz megjelenik, eltűnik, visszajön")
        for step in ("megjelent", "visszajött"):
            mod = plug()
            got = wait_links(["dac_d"])
            ml.check(got == ["dac_d"], f"{step}: a 2. kimenet csak a DAC D-re kötődik: {got}")
            a, d = record(step[:4], tone)
            ml.check(low(a) and high(d), f"{step}: " + fmt(a, d))
            unplug(mod)
            got = wait_links([])
            ml.check(got == [], f"eltávolítva: nincs kapcsolat: {got}")
        a, _ = record("eltunt", tone)
        ml.check(low(a), f"eltávolítva: a DAC A-n csak a mély sáv szól: 100 Hz {a[100]:.1f} / 4 kHz {a[4000]:.1f} dBFS")
    finally:
        if eng is not None:
            eng.send_signal(signal.SIGTERM)
            try:
                rc = eng.wait(10)
            except subprocess.TimeoutExpired:
                eng.kill()
                rc = "nem állt le"
            ml.check(rc == 0, f"a motor rendben leállt ({rc})")

    print("\n%s (%d hiba)" % ("SIKERTELEN" if ml.fails else "MINDEN ÉLŐ TESZT SIKERES", ml.fails))
    return 1 if ml.fails else 0


if __name__ == "__main__":
    sys.exit(main())
