#!/usr/bin/env python3
"""
A kimenetek együttfutása, élő teszt valódi PipeWire-gráfon. A multiout_live.sh keretében fut:
  tests/live/multiout_live.sh build python3 -I tests/live/multiout_sync_live.py

Zajjel, a DAC A és a DAC B monitora egyetlen felvevő két csatornáján, kereszt-korreláció. A felvétel saját eltolódását
(az ütemezőt adó hangkártya monitora egy quantummal később is olvasható lehet) a motor nélkül, a két hangkártyára
egyszerre kötött zajjal mérjük, és levonjuk.

Keresztváltónál (mindkét út a teljes jelet kapja) az eltolódás minden esetben 0 minta: indulás, ki-be kapcsolás,
quantum- és rátaváltás lejátszás közben, módváltás, visszatérő 2. hangkártya, rendszerhang-felmintavételezés.
Független zónáknál a 2. kimenet pontosan egy quantummal később szól.
"""
import os, random, struct, subprocess, sys, time, wave

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from wsclient import WS, aq_port  # noqa: E402
import multiout_live as ml        # noqa: E402

PORT = aq_port()
WORK = os.environ["AQ_WORK"]
XO = {"type": "set_multiout", "enabled": True, "mode": "crossover", "crossovers": [500],
      "outputs": [{"band": -1}, {"sink": "dac_b", "band": -1}]}
ZONES = {"type": "set_multiout", "enabled": True, "mode": "zones", "outputs": [{}, {"sink": "dac_b"}]}


def sh(*a):
    return subprocess.run(a, capture_output=True, text=True).stdout


def link(src, dst, timeout=5.0):
    """Állapotra vár: a kapcsolat akkor köthető, ha mindkét port megjelent."""
    end = time.time() + timeout
    while subprocess.run(["pw-link", src, dst], capture_output=True).returncode and time.time() < end:
        time.sleep(0.1)


def noise(path, sec=120):
    rnd = random.Random(1)
    w = wave.open(path, "wb")
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(48000)
    w.writeframes(b"".join(struct.pack("<hh", v, v) for v in (rnd.randint(-9800, 9800) for _ in range(48000 * sec))))
    w.close()


def lag(rate=48000):
    """A DAC B késése a DAC A-hoz a futó zajon (minta; nyers, a felvétel eltolódásával) és a korrelációs csúcs."""
    f = os.path.join(WORK, "sync.wav")
    rec = subprocess.Popen(["pw-record", "--target", "0", "-P", "{ node.name = aq_syncrec }", "--rate", str(rate),
                            "--channels", "2", "--format", "s16", f])
    link("dac_a:monitor_FL", "aq_syncrec:input_FL")
    link("dac_b:monitor_FL", "aq_syncrec:input_FR")
    time.sleep(2.6)
    rec.terminate(); rec.wait()
    out = subprocess.run([sys.executable, "-I", os.path.join(HERE, "lag_probe.py"), f, f, "stereo"],
                         capture_output=True, text=True).stdout.split()
    return (int(out[0]), float(out[2])) if len(out) > 2 else (99999, 0.0)


def quantum(node="dac_a"):
    """A gráf quantuma és rátája a DAC A sorából (pw-top). A pw-top néha olyan sort ad, amelyben a ráta még 0 (a gráf
    éppen vált): az nem mérés, ezért újra kérdezünk."""
    for _ in range(4):
        q = (0, 0)
        for l in sh("pw-top", "-b", "-n", "2").splitlines():
            c = l.split()
            if len(c) > 4 and c[-1] == node and c[2].isdigit() and c[3].isdigit() and int(c[2]) and int(c[3]):
                q = (int(c[2]), int(c[3]))
        if q[1]:
            break
        time.sleep(0.5)
    return q


def main():
    wav = os.path.join(WORK, "sync_noise.wav")
    noise(wav)

    print("[1] A felvétel saját eltolódása (motor nélkül, egy forrás a két hangkártyán)")
    p = subprocess.Popen(["pw-play", "--target", "0", "-P", "{ node.name = aq_direct }", "--latency", "1024", wav])
    for d in ("dac_a", "dac_b"):
        for ch in ("FL", "FR"):
            link(f"aq_direct:output_{ch}", f"{d}:playback_{ch}")
    time.sleep(0.5)
    q0 = quantum()[0]
    base, peak = lag()
    p.terminate(); p.wait()
    ml.check(q0 > 0 and base in (0, -q0) and peak > 20, f"a felvétel saját eltolódása: {base} minta (0 vagy −1 quantum = {q0})")
    late = 1 if base else 0   # quantumban; ezzel javítjuk a többi mérést

    ws = WS(PORT)
    ws.send({"type": "hello", "client": "multiout_sync_live"})
    ws.send({"type": "subscribe", "spectrum": 0})
    play = subprocess.Popen(["pw-play", "--target", "aqulify_sink", "--latency", "1024", wav])
    time.sleep(1.5)

    def expect(name, zones=False, rate=48000, want_q=None):
        q, r = quantum()
        l, pk = lag(rate)
        got = l + late * q
        want = q if zones else 0
        ml.check(got == want and pk > 20 and r == rate and want_q in (None, q),
                 f"{name}: {got} minta (elvárt {want}; quantum {q}, {r} Hz, csúcs {pk:g}×)")

    try:
        print("[2] Keresztváltó szóló zene mellé kapcsolva, ki-be kapcsolás, módváltás")
        ws.send(XO); time.sleep(1.2); expect("bekapcsolás")
        for _ in range(2):
            ws.send({"type": "set_multiout", "enabled": False}); time.sleep(0.5)
            ws.send(XO); time.sleep(1.2)
        expect("ki-be kapcsolás")
        ws.send(ZONES); time.sleep(1.0); expect("független zónák", zones=True)
        ws.send(XO); time.sleep(1.0); expect("vissza keresztváltóra")

        print("[3] Pufferméret- és rátaváltás lejátszás közben")
        for q in (256, 1024):
            ws.send({"type": "set_audio_opts", "opts": {"buffer": q}}); time.sleep(1.2)
            expect(f"puffer {q}", want_q=q)
        for r in (44100, 48000):
            sh("pw-metadata", "-n", "settings", "0", "clock.force-rate", str(r)); time.sleep(2.0)
            expect(f"mintavétel {r} Hz", rate=r)
        sh("pw-metadata", "-n", "settings", "0", "clock.force-rate", "0")

        print("[4] A 2. hangkártya eltűnik és visszajön: magától visszakapcsolódik")
        sh("pw-cli", "destroy", "dac_b"); time.sleep(1.0)
        ml.check("zone2" not in sh("pw-link", "-l"), "eltűnt: a 2. kimenetnek nincs kapcsolata")
        sh("pw-cli", "create-node", "adapter", "{ factory.name = support.null-audio-sink node.name = dac_b node.description = dac_b "
           "media.class = Audio/Sink audio.position = [ FL FR ] object.linger = true node.driver = true "
           "priority.driver = 1000 priority.session = 1000 }")
        time.sleep(2.5); expect("visszajött")

        print("[5] Rendszerhang-felmintavételezés mellett (a bemenet külön ütemezőn fut)")
        sh("pw-metadata", "-n", "settings", "0", "clock.allowed-rates", "[ 44100 48000 88200 96000 ]")
        ws.send({"type": "set_audio_opts", "opts": {"rateMode": "follow", "keepAwake": False, "upsampleRule": 1, "upsampleSystemAudio": True}})
        time.sleep(7.0)
        r = quantum()[1]
        ml.check(r > 48000, f"a felmintavételezés fut: {r} Hz")
        expect("felmintavételezéssel", rate=r)
        st = ml.fresh_status(ws)["zones"][0]
        ml.check(st["underruns"] == 0, f"alulcsordulás a 2. kimeneten: {st['underruns']}")
        ws.send({"type": "set_audio_opts", "opts": {"upsampleRule": 0, "upsampleSystemAudio": False}})
        time.sleep(4.0); expect("felmintavételezés után")
    finally:
        play.terminate(); play.wait()
    ws.send({"type": "set_multiout", "enabled": False})

    print("\n%s (%d hiba)" % ("SIKERTELEN" if ml.fails else "MINDEN ÉLŐ TESZT SIKERES", ml.fails))
    return 1 if ml.fails else 0


if __name__ == "__main__":
    sys.exit(main())