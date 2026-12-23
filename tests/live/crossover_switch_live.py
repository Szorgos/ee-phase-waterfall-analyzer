#!/usr/bin/env python3
"""
A keresztváltó bekapcsolása közvetlenül a rendszer kártyaváltása után (K4), valódi PipeWire-gráfon. A multiout_live.sh
keretében fut:  tests/live/multiout_live.sh build python3 -I tests/live/crossover_switch_live.py

A motor a rendszer kártyaváltását legfeljebb kb. 1 s késéssel követi, az élő keresztváltó viszont az eszközéhez köti a fő
kimenetet. Elvárás: bármikor jön a bekapcsolás a váltás után, a fő kimenet az új kártyára köt, és az lesz a mentett is.
1. A kimenet a rendszer kártyáját követi (keep_default): 0,1 / 0,2 / 0,5 / 1 s, késleltetésenként két kör, oda és vissza.
2. Az Aqulify az alapértelmezett, és a felhasználó a rendszer hangpaneljén választ kártyát: 0,2 s, két kör.
Közben 100 Hz + 4 kHz szól: a 2. kimenetre (magas út) az átmenet alatt sem juthat 100 Hz.
"""
import math, os, signal, struct, subprocess, sys, time, wave

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS               # noqa: E402
import crossover_restart_live as cr   # noqa: E402
import multiout_live as ml            # noqa: E402

ZONE_SINK = "aq_test_speaker"
CROSSOVER = {"type": "set_multiout", "enabled": True, "mode": "crossover", "slope": 24, "crossovers": [500],
             "outputs": [{"band": 0}, {"sink": ZONE_SINK, "band": 1}]}


def peaks(path, freqs, win=4096):
    """A legnagyobb szint (dBFS) frekvenciánként, 85 ms-os Hann-ablakokban a teljes felvételen."""
    with wave.open(path, "rb") as w:
        sr, ch, data = w.getframerate(), w.getnchannels(), w.readframes(w.getnframes())
    x = struct.unpack("<%dh" % (len(data) // 2), data)[::ch]
    hann = [0.5 - 0.5 * math.cos(2 * math.pi * i / win) for i in range(win)]
    out = {}
    for f in freqs:
        c = [hann[i] * math.cos(2 * math.pi * f * i / sr) for i in range(win)]
        s = [hann[i] * math.sin(2 * math.pi * f * i / sr) for i in range(win)]
        top = 0.0
        for p in range(0, len(x) - win + 1, win // 2):
            b = x[p:p + win]
            top = max(top, math.hypot(sum(map(float.__mul__, map(float, b), c)), sum(map(float.__mul__, map(float, b), s))))
        out[f] = 20 * math.log10(max(top * 4 / win / 32768, 1e-6))
    return out


def connect():
    ws = WS(cr.PORT)
    ws.send({"type": "hello", "client": "crossover_switch_live"})
    ws.send({"type": "subscribe", "spectrum": 0})
    ws.wait_type("state", limit=5000)
    return ws


def steady(cond, hold, timeout=15.0):
    """Igaz, ha a feltétel hold másodpercig megszakítás nélkül fennáll (a stream átépülésekor a kapcsolat egy pillanatra eltűnik)."""
    end, since = time.time() + timeout, None
    while time.time() < end:
        since = (since or time.time()) if cond() else None
        if since and time.time() - since >= hold:
            return True
        time.sleep(0.05)
    return False


def one_round(ws, name, old, new, delay, phase):
    """Egy kör: a kimenet az old kártyán áll, a rendszer a new-ra vált, és delay múlva bekapcsol a keresztváltó."""
    ws.send({"type": "set_multiout", "enabled": False})
    ws.send({"type": "set_output_sink", "sink": old})
    if name == "követés":
        cr.system_default(old)
    # A motor másodpercenkénti körének nincs kívülről látható jele, ezért a kiindulásnak tartósnak kell lennie; a phase a
    # kör más pontjára viszi a váltást
    ready = steady(lambda: cr.links_of(cr.MAIN) == [old] and cr.links_of(cr.ZONE) == [] and cr.saved_sink() == old, 2.5 + phase)
    label = f"{name}, {delay:g} s, {old} -> {new}"
    if not ready:
        return ml.check(False, f"{label}: a kiindulás nem jött létre ({cr.links_of(cr.MAIN)}, mentett: {cr.saved_sink()})")
    wav = os.path.join(cr.WORK, "tweeter.wav")
    rec = subprocess.Popen(["pw-record", "--target", ZONE_SINK, "-P", "{ stream.capture.sink = true }", "--rate", "48000",
                            "--channels", "2", "--format", "s16", wav], stdout=subprocess.DEVNULL)
    time.sleep(0.5)
    t0 = time.time()
    cr.system_default(new)
    time.sleep(max(0.0, delay - (time.time() - t0)))
    at = cr.links_of(cr.MAIN)
    ws.send(CROSSOVER)
    live_on_old, end = False, time.time() + 4.0
    while time.time() < end:
        # Előbb a 2. kimenet: annak a kapcsolata jelzi, hogy a keresztváltó már él
        live = cr.links_of(cr.ZONE) != []
        live_on_old = live_on_old or (live and old in cr.links_of(cr.MAIN))
        time.sleep(0.05)
    rec.terminate()
    rec.wait()
    main, zone, saved, st = cr.links_of(cr.MAIN), cr.links_of(cr.ZONE), cr.saved_sink(), ml.fresh_status(None)
    ml.check(st.get("enabled") is True and st.get("mode") == "crossover" and main == [new] and zone == [ZONE_SINK]
             and saved == new and not live_on_old,
             f"{label}: fő kimenet {main} (bekapcsoláskor {at}), 2. kimenet {zone}, mentett {saved}, él: {st.get('enabled')}"
             + (", közben a régi kártyán is szólt" if live_on_old else ""))
    p = peaks(wav, [100, 4000])
    ml.check(p[100] < -40 and p[4000] > -20, f"{label}: a magas út csúcsa 100 Hz {p[100]:.1f}, 4 kHz {p[4000]:.1f} dBFS")


def main():
    if not os.path.realpath(cr.CONF).startswith(os.path.realpath(cr.WORK) + os.sep):
        print("A beállításmappa nem a próba sajátja, a teszt nem fut:", cr.CONF)
        return 2
    pid = int(os.environ["AQ_ENGINE_PID"])
    exe = os.readlink(f"/proc/{pid}/exe")
    os.kill(pid, signal.SIGTERM)
    ml.check(cr.wait_for(lambda: not cr.alive(pid)), "a keret motorja leállt")
    keep = os.path.join(cr.CONF, "keep_default")
    tone = os.path.join(cr.WORK, "tone.wav")
    ml.tone(tone)

    for name, delays in (("követés", (0.1, 0.2, 0.5, 1.0)), ("hangpanel", (0.2,))):
        print(f"[{'1' if name == 'követés' else '2'}] {name}")
        if name == "követés":
            open(keep, "w").close()
        elif os.path.exists(keep):
            os.remove(keep)
        cr.system_default("dac_a")
        eng = cr.start(exe, f"engine_switch_{len(delays)}.log")
        player = None
        try:
            ml.check(cr.wait_for(lambda: cr.links_of(cr.MAIN) == ["dac_a"]), f"a kimenet a DAC A-n: {cr.links_of(cr.MAIN)}")
            player = subprocess.Popen(["sh", "-c", 'while pw-play --target aqulify_sink "$0"; do :; done', tone],
                                      start_new_session=True)
            ws = connect()
            for i, delay in enumerate(delays):
                one_round(ws, name, "dac_a", "dac_b", delay, 0.2 * i)
                one_round(ws, name, "dac_b", "dac_a", delay, 0.2 * i + 0.5)
            ws.s.close()
        finally:
            if player:
                os.killpg(player.pid, signal.SIGTERM)
                player.wait()
            rc = cr.stop(eng)
            ml.check(rc == 0, f"a motor rendben leállt ({rc})")

    print("\n%s (%d hiba)" % ("SIKERTELEN" if ml.fails else "MINDEN ÉLŐ TESZT SIKERES", ml.fails))
    return 1 if ml.fails else 0


if __name__ == "__main__":
    sys.exit(main())