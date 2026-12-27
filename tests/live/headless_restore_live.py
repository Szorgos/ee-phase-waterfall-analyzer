#!/usr/bin/env python3
"""
Képernyő nélküli gép (pl. Raspberry Pi): a mentett beállítás újraindítás után, valódi PipeWire-gráfon.
A multiout_live.sh keretében fut:
  tests/live/multiout_live.sh build python3 -I tests/live/headless_restore_live.py

A visszaállítás alapértéke a „kérdezzen”, a kérdést viszont csak a helyi felület kapja meg. Képernyő nélkül nincs, aki
válaszoljon, ezért ott a mentett részek kérdés nélkül állnak vissza:
1. Képernyő nélkül, restore.json nélkül (új telepítés): EQ, előerősítés és hangopció beállítása, majd újraindítás után
   mind megvan, és a restore.json ettől nem jön létre.
2. Képernyővel ugyanez a mentés: a motor kérdez, addig az alapállapot él (a régi viselkedés).
3. „Soha” mellett képernyő nélkül sem áll vissza semmi.
4. A mentett élő keresztváltó akkor is visszaáll, ha a több kimenet része nincs kijelölve (hangszóróvédelem).
"""
import os, signal, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS, aq_port  # noqa: E402
import multiout_live as ml        # noqa: E402

PORT = aq_port()
WORK = os.environ["AQ_WORK"]
CONF = os.path.join(os.environ["XDG_CONFIG_HOME"], "aqulify")
RESTORE = os.path.join(CONF, "restore.json")
FREQ, GAIN, PREAMP = 3150, -4.5, -7.5


def wait_for(cond, timeout=15.0):
    end = time.time() + timeout
    while not cond() and time.time() < end:
        time.sleep(0.1)
    return cond()


def alive(pid):
    try:
        with open(f"/proc/{pid}/stat") as f:
            return f.read().rsplit(")", 1)[1].split()[0] != "Z"
    except FileNotFoundError:
        return False


def connect():
    end = time.time() + 15
    while True:
        try:
            return WS(PORT)
        except OSError:
            if time.time() > end:
                raise
            time.sleep(0.2)


def ask(msgs, answer):
    ws = connect()
    ws.send({"type": "hello", "client": "headless_restore_live"})
    ws.send({"type": "subscribe", "spectrum": 0})
    for m in msgs:
        ws.send(m)
    m = ws.wait_type(answer, limit=5000)
    ws.s.close()
    return m or {}


def has_band(v):
    """Van-e a motor állapotában a próba EQ-sávja."""
    if isinstance(v, dict):
        if abs(float(v.get("freq") or 0) - FREQ) < 1 and abs(float(v.get("gain") or 0) - GAIN) < 0.01:
            return True
        return any(has_band(x) for x in v.values())
    return isinstance(v, list) and any(has_band(x) for x in v)


def preamp_of(v):
    if isinstance(v, dict):
        for k, x in v.items():
            if k in ("preamp", "preampDb") and isinstance(x, (int, float)):
                return float(x)
        for x in v.values():
            p = preamp_of(x)
            if p is not None:
                return p
    return None


def live_state():
    """(EQ-sáv megvan, előerősítés, ébren tartás)"""
    st = ask([], "state")
    o = ask([{"type": "get_audio_opts", "opts": {}}], "audio_opts")
    return has_band(st), preamp_of(st), (o.get("opts") or o).get("keepAwake")


def start(exe, name, headless):
    path = os.path.join(WORK, name)
    env = dict(os.environ)
    env.pop("DISPLAY", None)
    env.pop("WAYLAND_DISPLAY", None)
    if not headless:
        env["DISPLAY"] = ":77"   # csak a felismeréshez: a motor nem nyit ablakot
    with open(path, "wb") as log:
        eng = subprocess.Popen([exe, "--port", str(PORT)] + (["--headless"] if headless else []),
                               stdout=log, stderr=subprocess.STDOUT, env=env)
    connect().s.close()
    return eng, path


def stop(eng):
    eng.send_signal(signal.SIGTERM)
    try:
        rc = eng.wait(15)
    except subprocess.TimeoutExpired:
        eng.kill()
        rc = "nem állt le"
    ml.check(rc == 0, f"a motor rendben leállt ({rc})")


def log_has(path, text):
    with open(path, encoding="utf-8", errors="replace") as f:
        return text in f.read()


def size(name):
    try:
        return os.path.getsize(os.path.join(CONF, name))
    except OSError:
        return 0


def main():
    if not os.path.realpath(CONF).startswith(os.path.realpath(WORK) + os.sep):
        print("A beállításmappa nem a próba sajátja, a teszt nem fut:", CONF)
        return 2
    pid = int(os.environ["AQ_ENGINE_PID"])
    exe = os.readlink(f"/proc/{pid}/exe")
    os.kill(pid, signal.SIGTERM)
    ml.check(wait_for(lambda: not alive(pid)), "a keret motorja leállt")
    os.remove(RESTORE)   # új telepítés: a visszaállítás módja az alapérték („kérdezzen”)

    print("[1] Képernyő nélkül: beállítás, majd újraindítás")
    eng, _ = start(exe, "headless_1.log", True)
    ask([{"type": "set_module_eq", "val": 1},
         {"type": "set_eq", "bands": [{"type": 1, "mode": 0, "freq": FREQ, "gain": GAIN, "q": 1.0}], "preamp": PREAMP}], "state")
    ask([{"type": "set_audio_opts", "opts": {"keepAwake": True}}], "audio_opts")
    ml.check(wait_for(lambda: live_state() == (True, PREAMP, True)), f"újraindítás előtt él: {live_state()}")
    ml.check(wait_for(lambda: size("params.bin") > 0), "a lánc lemezre került")
    stop(eng)
    eng, log = start(exe, "headless_2.log", True)
    ok = wait_for(lambda: live_state() == (True, PREAMP, True), 6.0)
    ml.check(ok, f"újraindítás után (EQ-sáv, előerősítés, ébren tartás): {live_state()}")
    ml.check(log_has(log, "Képernyő nélküli gép: a mentett beállítás kérdés nélkül visszaállt"), "a napló jelzi a visszaállítást")
    ml.check(ask([], "restore").get("pending") is False, "nincs nyitott kérdés")
    ml.check(not os.path.exists(RESTORE), "a visszaállítás módja nem változott (nincs restore.json)")
    stop(eng)

    print("[2] Képernyővel: a motor kérdez, addig az alapállapot él")
    eng, log = start(exe, "display.log", False)
    time.sleep(1.5)
    s = live_state()
    ml.check(s[0] is False and s[2] is False and ask([], "restore").get("pending") is True, f"nyitott kérdés, alapállapot: {s}")
    ml.check(not log_has(log, "Képernyő nélküli gép"), "képernyővel nincs kérdés nélküli visszaállítás")
    stop(eng)

    print("[3] „Soha”: képernyő nélkül sem áll vissza semmi")
    with open(RESTORE, "w", encoding="utf-8") as f:
        f.write('{"mode":"never"}')
    eng, log = start(exe, "never.log", True)
    time.sleep(1.5)
    s = live_state()
    ml.check(s[0] is False and s[2] is False, f"alapállapot: {s}")

    print("[4] Mentett élő keresztváltó, a több kimenet része nincs kijelölve")
    ask([{"type": "set_multiout", "enabled": True, "mode": "crossover", "slope": 24, "crossovers": [500],
          "outputs": [{"band": 0}, {"sink": "dac_b", "band": 1}]}], "multiout")
    ml.check(wait_for(lambda: size("multiout.bin") > 0), "a keresztváltó lemezre került")
    ask([{"type": "restore_mode", "mode": "ask", "parts": {"chain": True, "multi": False, "audio": True}}], "restore")
    time.sleep(0.5)
    stop(eng)
    eng, log = start(exe, "crossover.log", True)
    time.sleep(1.5)
    st = ml.fresh_status(None)
    ml.check(st.get("enabled") is True and st.get("mode") == "crossover", "a keresztváltó képernyő nélkül is visszaállt")
    stop(eng)

    print("\n%s (%d hiba)" % ("SIKERTELEN" if ml.fails else "MINDEN ÉLŐ TESZT SIKERES", ml.fails))
    return 1 if ml.fails else 0


if __name__ == "__main__":
    sys.exit(main())
