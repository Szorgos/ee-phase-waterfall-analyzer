#!/usr/bin/env python3
"""
A rendszer hangpaneljén választott hangkártya futó keresztváltónál (K4b), valódi PipeWire-gráfon. A multiout_live.sh
keretében fut:  tests/live/multiout_live.sh build python3 -I tests/live/crossover_panel_live.py

Az Aqulify az alapértelmezett kimenet. Keresztváltó nélkül a hangpanelen választott kártya lesz a DSP kimenete, és mentődik;
futó keresztváltónál a fő kimenet és a mentett kártya marad, az alapértelmezett pedig visszaáll az Aqulify-ra. Kártyát
váltani az Aqulify-ban lehet. Ha a fő kártya hiányzik, a hangpanel választása sem viheti a sávját másik kártyára.
"""
import os, signal, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import crossover_restart_live as cr   # noqa: E402
import crossover_switch_live as sw    # noqa: E402
import multiout_live as ml            # noqa: E402


def default_sink():
    return subprocess.run(["pactl", "get-default-sink"], capture_output=True, text=True).stdout.strip()


def moved(sink):
    """A fő kimenet és a mentett kártya is a megadott, és ez meg is marad."""
    return sw.steady(lambda: cr.links_of(cr.MAIN) == [sink] and cr.saved_sink() == sink, 1.5)


def panel(sink):
    """Választás a hangpanelen; a fő kimenet összes célja onnantól, hogy a motor észrevette (visszaállt az Aqulify)."""
    cr.system_default(sink)
    seen, end, noticed = set(), time.time() + 15.0, None
    while time.time() < (noticed + 3.0 if noticed else end):
        seen.update(cr.links_of(cr.MAIN))
        if not noticed and default_sink() == "aqulify_sink":
            noticed = time.time()
        time.sleep(0.05)
    return sorted(seen), noticed is not None


def live():
    st = ml.fresh_status(None)
    return st.get("enabled") is True and st.get("mode") == "crossover" and cr.links_of(cr.ZONE) == [sw.ZONE_SINK]


def main():
    if not os.path.realpath(cr.CONF).startswith(os.path.realpath(cr.WORK) + os.sep):
        print("A beállításmappa nem a próba sajátja, a teszt nem fut:", cr.CONF)
        return 2
    pid = int(os.environ["AQ_ENGINE_PID"])
    exe = os.readlink(f"/proc/{pid}/exe")
    os.kill(pid, signal.SIGTERM)
    ml.check(cr.wait_for(lambda: not cr.alive(pid)), "a keret motorja leállt")
    keep = os.path.join(cr.CONF, "keep_default")
    if os.path.exists(keep):
        os.remove(keep)
    cr.system_default("dac_a")
    eng = cr.start(exe, "engine_panel.log")
    try:
        ml.check(cr.wait_for(lambda: cr.links_of(cr.MAIN) == ["dac_a"] and default_sink() == "aqulify_sink"),
                 f"a kimenet a DAC A-n, az alapértelmezett az Aqulify: {cr.links_of(cr.MAIN)}, {default_sink()}")
        ws = sw.connect()

        print("[1] Keresztváltó nélkül a hangpanel választása átviszi a kimenetet")
        cr.system_default("dac_b")
        ml.check(moved("dac_b"), f"hangpanel DAC B: fő kimenet {cr.links_of(cr.MAIN)}, mentett {cr.saved_sink()}")
        ws.send({"type": "set_output_sink", "sink": "dac_a"})
        ml.check(moved("dac_a"), f"vissza a DAC A-ra az Aqulify-ban: {cr.links_of(cr.MAIN)}, mentett {cr.saved_sink()}")

        print("[2] Futó keresztváltónál a fő kimenet a kártyáján marad")
        ws.send(sw.CROSSOVER)
        ml.check(sw.steady(live, 0.5) and moved("dac_a"), f"a keresztváltó a DAC A-n él: {cr.links_of(cr.MAIN)}")
        seen, back = panel("dac_b")
        ml.check(seen == ["dac_a"] and cr.saved_sink() == "dac_a" and back and live(),
                 f"hangpanel DAC B: fő kimenet végig {seen}, mentett {cr.saved_sink()}, alapértelmezett {default_sink()}")

        print("[3] Az Aqulify-ban futó keresztváltónál is lehet kártyát váltani")
        mod = subprocess.run(["pactl", "load-module", "module-null-sink", "sink_name=dac_c"],
                             capture_output=True, text=True).stdout.strip()
        cr.wait_for(lambda: "\tdac_c\t" in subprocess.run(["pactl", "list", "short", "sinks"], capture_output=True, text=True).stdout)
        time.sleep(1.0)
        ws.send({"type": "set_output_sink", "sink": "dac_c"})
        ml.check(moved("dac_c") and live(), f"Aqulify, DAC C: fő kimenet {cr.links_of(cr.MAIN)}, mentett {cr.saved_sink()}")

        print("[4] A fő kártya eltűnik: a kimenet néma marad, a hangpanel választása sem viszi máshová")
        subprocess.run(["pactl", "unload-module", mod])
        ml.check(sw.steady(lambda: cr.links_of(cr.MAIN) == [], 1.5), f"a DAC C nélkül nincs kapcsolat: {cr.links_of(cr.MAIN)}")
        seen, back = panel("dac_b")
        ml.check(seen == [] and cr.saved_sink() == "dac_c" and back,
                 f"hangpanel DAC B: fő kimenet végig {seen}, mentett {cr.saved_sink()}, alapértelmezett {default_sink()}")
        subprocess.run(["pactl", "load-module", "module-null-sink", "sink_name=dac_c"], stdout=subprocess.DEVNULL)
        ml.check(moved("dac_c") and live(), f"a DAC C visszatért: fő kimenet {cr.links_of(cr.MAIN)}, mentett {cr.saved_sink()}")

        print("[5] Kikapcsolás után a kimenet marad, és a hangpanel következő választása megint érvényes")
        ws.send({"type": "set_multiout", "enabled": False})
        ml.check(sw.steady(lambda: cr.links_of(cr.MAIN) == ["dac_c"] and cr.links_of(cr.ZONE) == [], 3.0),
                 f"kikapcsolva: fő kimenet {cr.links_of(cr.MAIN)}, mentett {cr.saved_sink()}")
        cr.system_default("dac_b")
        ml.check(moved("dac_b"), f"hangpanel DAC B: fő kimenet {cr.links_of(cr.MAIN)}, mentett {cr.saved_sink()}")
        ws.s.close()
    finally:
        rc = cr.stop(eng)
        ml.check(rc == 0, f"a motor rendben leállt ({rc})")

    print("\n%s (%d hiba)" % ("SIKERTELEN" if ml.fails else "MINDEN ÉLŐ TESZT SIKERES", ml.fails))
    return 1 if ml.fails else 0


if __name__ == "__main__":
    sys.exit(main())
