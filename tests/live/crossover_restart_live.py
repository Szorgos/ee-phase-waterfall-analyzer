#!/usr/bin/env python3
"""
Élő keresztváltó és a mentett hangkártya, újraindítással, valódi PipeWire-gráfon. A multiout_live.sh keretében fut:
  tests/live/multiout_live.sh build python3 -I tests/live/crossover_restart_live.py

Telepítéskor adott „N” mellett (keep_default) a kimenet a rendszer alapértelmezett hangkártyáját követi, mentés nélkül:
1. A felhasználó a DAC A-t választja (ez a mentett), majd a rendszer a DAC B-re vált: a kimenet követi.
2. Itt kapcsol be a keresztváltó: a DAC B lesz a mentett, és rendszerváltáskor sem mozdul el róla.
3. Újraindítás után a keresztváltó él, és a fő kimenet végig a DAC B-n marad; a DAC A-n nem szólhat meg egy sáv.
"""
import os, signal, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS, aq_port  # noqa: E402
import multiout_live as ml        # noqa: E402

PORT = aq_port()
WORK = os.environ["AQ_WORK"]
CONF = os.path.join(os.environ["XDG_CONFIG_HOME"], "aqulify")
MAIN, ZONE = "aqulify_sink_output", "aqulify_sink_zone2_output"


def links_of(node):
    """A csomópont kimenő kapcsolatai: a cél csomópontok neve, rendezve."""
    out, cur = set(), ""
    for l in subprocess.run(["pw-link", "-l"], capture_output=True, text=True).stdout.splitlines():
        if not l.startswith(" "):
            cur = l.split(":")[0]
        elif "|->" in l and cur == node:
            out.add(l.split("|->")[1].strip().split(":")[0])
    return sorted(out)


def wait_for(cond, timeout=15.0):
    end = time.time() + timeout
    while not cond() and time.time() < end:
        time.sleep(0.1)
    return cond()


def main_targets(sec):
    """A fő kimenet összes célja, amely ennyi idő alatt előfordult."""
    seen, end = set(), time.time() + sec
    while time.time() < end:
        seen.update(links_of(MAIN))
        time.sleep(0.1)
    return sorted(seen)


def system_default(sink):
    subprocess.run(["pactl", "set-default-sink", sink], check=True)


def saved_sink():
    try:
        with open(os.path.join(CONF, "output_sink.txt"), encoding="utf-8") as f:
            return f.read().strip()
    except FileNotFoundError:
        return ""


def send(msg):
    ws = WS(PORT)
    ws.send({"type": "hello", "client": "crossover_restart_live"})
    ws.wait_type("state", limit=5000)
    ws.send(msg)
    time.sleep(0.3)
    ws.s.close()


def alive(pid):
    try:
        with open(f"/proc/{pid}/stat") as f:
            return f.read().rsplit(")", 1)[1].split()[0] != "Z"
    except FileNotFoundError:
        return False


def start(exe, name):
    with open(os.path.join(WORK, name), "wb") as log:
        return subprocess.Popen([exe, "--port", str(PORT)], stdout=log, stderr=subprocess.STDOUT)


def stop(eng):
    eng.send_signal(signal.SIGTERM)
    try:
        return eng.wait(15)
    except subprocess.TimeoutExpired:
        eng.kill()
        return "nem állt le"


def main():
    if not os.path.realpath(CONF).startswith(os.path.realpath(WORK) + os.sep):
        print("A beállításmappa nem a próba sajátja, a teszt nem fut:", CONF)
        return 2
    pid = int(os.environ["AQ_ENGINE_PID"])
    exe = os.readlink(f"/proc/{pid}/exe")
    os.kill(pid, signal.SIGTERM)
    ml.check(wait_for(lambda: not alive(pid)), "a keret motorja leállt")
    open(os.path.join(CONF, "keep_default"), "w").close()
    system_default("dac_a")
    eng = start(exe, "engine_keep.log")
    try:
        print("[1] Mentett kártya: DAC A, a követés a DAC B-re visz")
        ml.check(wait_for(lambda: links_of(MAIN) == ["dac_a"]), f"a kimenet a DAC A-n: {links_of(MAIN)}")
        send({"type": "set_output_sink", "sink": "dac_a"})
        ml.check(wait_for(lambda: saved_sink() == "dac_a"), f"a mentett kártya: {saved_sink()}")
        system_default("dac_b")
        ml.check(wait_for(lambda: links_of(MAIN) == ["dac_b"]), f"a rendszer DAC B-re váltott, a kimenet követi: {links_of(MAIN)}")

        # A kapcsolatot a WirePlumber azonnal átköti, a motor a másodpercenkénti körében veszi át; ennek nincs kívülről látható jele
        time.sleep(2.5)

        print("[2] A keresztváltó a DAC B-n kapcsol be")
        send({"type": "set_multiout", "enabled": True, "mode": "crossover", "slope": 24, "crossovers": [500],
              "outputs": [{"band": 0}, {"sink": "aq_test_speaker", "band": 1}]})
        ml.check(wait_for(lambda: links_of(ZONE) == ["aq_test_speaker"] and links_of(MAIN) == ["dac_b"]),
                 f"fő kimenet: {links_of(MAIN)}, 2. kimenet: {links_of(ZONE)}")
        ml.check(wait_for(lambda: saved_sink() == "dac_b", 5.0), f"a mentett kártya: {saved_sink()}")
        system_default("dac_a")
        got = main_targets(4.0)
        ml.check(got == ["dac_b"], f"a rendszer DAC A-ra váltott, a fő kimenet végig: {got}")
        send({"type": "restore_mode", "mode": "always", "parts": {"chain": False, "multi": True, "audio": False}})
        time.sleep(1.5)

        print("[3] Újraindítás")
        rc = stop(eng)
        ml.check(rc == 0, f"a motor rendben leállt ({rc})")
        eng = start(exe, "engine_restarted.log")
        got = main_targets(8.0)
        st = ml.fresh_status(None)
        ml.check(st.get("enabled") is True and st.get("mode") == "crossover" and links_of(ZONE) == ["aq_test_speaker"],
                 f"a keresztváltó él, 2. kimenet: {links_of(ZONE)}")
        ml.check(got == ["dac_b"] and links_of(MAIN) == ["dac_b"], f"a fő kimenet végig: {got}")
    finally:
        rc = stop(eng)
        ml.check(rc == 0, f"a motor rendben leállt ({rc})")

    print("\n%s (%d hiba)" % ("SIKERTELEN" if ml.fails else "MINDEN ÉLŐ TESZT SIKERES", ml.fails))
    return 1 if ml.fails else 0


if __name__ == "__main__":
    sys.exit(main())