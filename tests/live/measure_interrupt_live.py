#!/usr/bin/env python3
"""
Szobamérés közben megszakadó motor, újraindítással (K1, K6). A multiout_live.sh keretében fut:
  tests/live/multiout_live.sh build python3 -I tests/live/measure_interrupt_live.py

1. A felhasználó lánca: -6 dB előerősítés, bekapcsolt EQ (egy sáv), 30 Hz-es mélyvágás; ez a lemezre kerül.
2. Mérés közben (a mérőjel szól, a lánc mérési módban van) egy második kliens csatlakozik: a felhasználó láncát látja.
   Az első kliens közben -9 dB-re állítja az előerősítést.
3. A mentési késleltetésnél (0,6 s) hosszabb ideig futó mérés közben a motort kill -9 állítja meg.
4. Újraindítás után az EQ, a mélyvágás és a mérés közbeni állítás is megvan.
A mérés a null-kimenetre játszik, és annak a monitorát veszi fel: hang nem szól.
"""
import json, os, signal, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS, aq_port  # noqa: E402

PORT = aq_port()
WORK = os.environ["AQ_WORK"]
CONF = os.path.join(os.environ["XDG_CONFIG_HOME"], "aqulify")
fails = 0


def check(cond, what):
    global fails
    print(("  [OK]   " if cond else "  [HIBA] ") + what, flush=True)
    if not cond:
        fails += 1
    return cond


def wait_any(ws, types, limit=20000):
    for _ in range(limit):
        op, p = ws.recv()
        if op != 1:
            continue
        try:
            m = json.loads(p)
        except ValueError:
            continue
        if m.get("type") in types:
            return m
    return None


def connect():
    """Új kliens és az első state üzenete; a motor indulását legfeljebb 20 s-ig várja."""
    end = time.time() + 20
    while True:
        try:
            ws = WS(PORT)
            break
        except (OSError, EOFError):
            if time.time() > end:
                raise
            time.sleep(0.2)
    ws.send({"type": "hello", "client": "measure_interrupt_live"})
    return ws, wait_any(ws, ("state",))


def chain(st):
    """(előerősítés, EQ be, mélyvágás Hz, sávok száma) egy state üzenetből."""
    return (st.get("preamp"), st.get("modules", {}).get("eq"), st.get("monoBass", {}).get("subsonicHz"), len(st.get("bands", [])))


def alive(pid):
    try:
        with open(f"/proc/{pid}/stat") as f:
            return f.read().rsplit(")", 1)[1].split()[0] != "Z"
    except FileNotFoundError:
        return False


def start(exe, name):
    with open(os.path.join(WORK, name), "wb") as log:
        return subprocess.Popen([exe, "--port", str(PORT)], stdout=log, stderr=subprocess.STDOUT)


def files():
    """A beállításmappa fájljainak tartalma a restore.json nélkül (a mentés megvárásához)."""
    out = {}
    for d, _, names in os.walk(CONF):
        for n in names:
            if n == "restore.json":
                continue
            p = os.path.join(d, n)
            try:
                with open(p, "rb") as f:
                    out[p] = f.read()
            except OSError:
                pass
    return out


def wait_for(cond, timeout=15.0):
    end = time.time() + timeout
    while not cond() and time.time() < end:
        time.sleep(0.1)
    return cond()


def main():
    if not os.path.realpath(CONF).startswith(os.path.realpath(WORK) + os.sep):
        print("A beállításmappa nem a próba sajátja, a teszt nem fut:", CONF)
        return 2
    pid = int(os.environ["AQ_ENGINE_PID"])
    exe = os.readlink(f"/proc/{pid}/exe")
    os.kill(pid, signal.SIGTERM)   # a keret motorja helyett saját példány, mert ezt a próba kill -9-cel állítja meg
    check(wait_for(lambda: not alive(pid)), "a keret motorja leállt")
    eng = start(exe, "engine_measure.log")
    try:
        print("[1] A felhasználó lánca")
        ws, _ = connect()
        ws.send({"type": "restore_mode", "mode": "always", "parts": {"chain": True, "multi": False, "audio": False}})
        before = files()
        ws.send({"type": "set_module_eq", "val": 1})
        ws.send({"type": "set_eq", "bands": [{"type": 1, "freq": 63, "gain": -5, "q": 2}], "preamp": -6})
        ws.send({"type": "set_mono", "subsonic": 30})
        want = (-6.0, 1, 30, 1)
        end = time.time() + 10
        while True:   # a beállítások sorban lépnek életbe
            probe, st = connect()
            probe.s.close()
            if chain(st) == want or time.time() > end:
                break
            time.sleep(0.1)
        check(chain(st) == want, f"előerősítés, EQ, mélyvágás, sávok: {chain(st)}")
        check(wait_for(lambda: files() != before), "a beállítás a lemezre került")
        time.sleep(1.0)   # a 0,6 s-os mentési késleltetés biztosan lejár a mérés előtt

        print("[2] Mérés közben")
        ws.send({"type": "start_measurement", "channel": "left", "duration": 15, "level_db": -30, "input_device": "dac_a"})
        m = wait_any(ws, ("measurement_progress", "measurement_error"))
        while m and m["type"] == "measurement_progress" and m.get("step_id") != "sweep_playback":
            m = wait_any(ws, ("measurement_progress", "measurement_error"))
        if not check(m and m.get("step_id") == "sweep_playback", f"a mérőjel szól: {str(m)[:120]}"):
            return 1
        ws2, st2 = connect()
        check(chain(st2) == want, f"a mérés közben csatlakozó kliens a felhasználó láncát látja: {chain(st2)}")
        ws.send({"type": "set_preamp", "val": -9})
        want = (-9.0, 1, 30, 1)
        saved_at = time.time()
        while time.time() < saved_at + 3.0:   # a mérés a mentési késleltetés után is fut
            m = wait_any(ws, ("measurement_progress", "measurement_result", "measurement_error"))
        check(m and m["type"] == "measurement_progress", "3 s múlva a mérés még fut")

        print("[3] kill -9 mérés közben, majd újraindítás")
        eng.kill()
        check(eng.wait(15) == -signal.SIGKILL, "a motor megállt")
        eng = start(exe, "engine_restarted.log")
        ws3, st3 = connect()
        check(chain(st3) == want, f"újraindítás után: {chain(st3)}, várt: {want}")
    finally:
        eng.send_signal(signal.SIGTERM)
        try:
            check(eng.wait(15) == 0, "a motor rendben leállt")
        except subprocess.TimeoutExpired:
            eng.kill()
            check(False, "a motor nem állt le")

    print("\n%s (%d hiba)" % ("SIKERTELEN" if fails else "MINDEN ÉLŐ TESZT SIKERES", fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
