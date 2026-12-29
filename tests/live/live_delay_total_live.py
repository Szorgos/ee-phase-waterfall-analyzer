#!/usr/bin/env python3
"""
A Hangzás nézet „Élő út” száma a ténylegesen mért késéshez képest, valódi motorral és PipeWire-gráffal:
  tests/live/multiout_live.sh build python3 -I tests/live/live_delay_total_live.py

Ugyanazt adja össze, amit a felület (gui5, livePathMs): quality.live.ms (a modulok), liveUpsample.latencyMs (a „Minden hang”
híd) és liveOutputMs (a kimenet). A rövid út (live_bridge_pair.hpp) késését és a szóló hang közbeni váltását is méri. A valódi késés: ennyivel később ér a hang a DAC A monitorára az Aqulify eszközön át, mint
közvetlenül a DAC A-ra játszva.
"""
import array, json, math, os, subprocess, sys, threading, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import av_sync_live as av            # noqa: E402
import multiout_live as ml           # noqa: E402
from wsclient import WS              # noqa: E402

UPS = {"rateMode": "follow", "keepAwake": False, "upsampleRule": 1, "upsampleSystemAudio": True, "upsampleTaps": 0,
       "upsamplePassbandEnd": 0.95, "upsampleStopbandBegin": 1.0, "upsamplePrecision": 28}


class Shown(threading.Thread):
    """Mit írna a kártya: a motor üzeneteiből, a felület szabálya szerint, másodpercenként."""

    def __init__(self):
        super().__init__(daemon=True)
        self.on, self.rows, self.short = True, [], False
        self.start()

    def run(self):
        ws, q, st = WS(av.PORT), None, {}
        ws.send({"type": "hello", "client": "live_delay_total"}); ws.send({"type": "subscribe", "spectrum": 0})
        while self.on:
            op, data = ws.recv()
            m = json.loads(data) if op == 1 else {}
            if m.get("type") not in ("state", "status"):
                continue
            q = m.get("quality") or q
            st.update({k: m[k] for k in ("liveUpsample", "path") if k in m})
            if "liveUpsample" in m:
                st["out"] = m.get("liveOutputMs")
            if q and st.get("liveUpsample") is not None:
                lu = st["liveUpsample"]
                bridge = lu.get("latencyMs", 0.0) if lu.get("active") else 0.0
                self.short = bool(lu.get("shortPath"))
                self.rows.append((time.monotonic(), q["live"]["ms"], bridge, st.get("out"), lu.get("converter"), lu.get("targetRate")))

    def stop(self):
        self.on = False
        self.join(3)


class Tape(threading.Thread):
    """A DAC monitorának folyamatos felvétele."""

    def __init__(self):
        super().__init__(daemon=True)
        self.p, self.on, self.x = av.Pulse("dac_a.monitor", True), True, array.array("f")
        self.start()

    def run(self):
        buf = array.array("f", [0.0] * av.CHUNK)
        while self.on and self.p.read(buf):
            self.x.extend(buf)
        self.p.close()


class Tone(threading.Thread):
    def __init__(self, hz=400.0, amp=0.2):
        super().__init__(daemon=True)
        self.on, self.w, self.amp = True, 2 * math.pi * hz / av.RATE, amp
        self.start()

    def run(self):
        p, n = av.Pulse("aqulify_sink", False), 0
        while self.on:
            p.write(array.array("f", [self.amp * math.sin(self.w * (n + i)) for i in range(av.CHUNK)]))
            n += av.CHUNK
        p.close()


def switching(eng, ups):
    """Szóló hang közben hosszúról rövidre és vissza: se kattanás, se hangerőugrás a kimenet felvételén."""
    eng.send(*av.OFF, {"type": "set_live_cap_mode", "mode": "long"}, {"type": "set_audio_opts", "opts": ups})
    tone, marks = Tone(), []
    time.sleep(10.0)
    tape = Tape()
    time.sleep(2.0)
    for mode in ("short", "long", "short", "long"):
        marks.append(len(tape.x))
        eng.send({"type": "set_live_cap_mode", "mode": mode})
        watch = Shown()
        time.sleep(4.0)
        watch.stop()
        ml.check(watch.short == (mode == "short"), f"váltás szóló hangnál: {'rövid' if mode == 'short' else 'hosszú'} út, híd {watch.rows[-1][2]:.0f} ms")
    tape.on = tone.on = False
    tape.join(2); tone.join(2)
    x, ref = tape.x, tape.x[av.RATE // 2:marks[0]]
    peak = max(map(abs, ref))
    step = max(abs(ref[i] - ref[i - 1]) for i in range(1, len(ref)))
    p2 = max(map(abs, x[marks[0]:]))
    s2 = max(abs(x[i] - x[i - 1]) for i in range(marks[0], len(x)))
    fade = 2 * peak / (0.020 * av.RATE)   # ennyit az átúsztatás maga is változtat mintánként
    ml.check(peak > 0.05 and p2 <= peak * 1.01 and s2 <= step * 1.05 + fade,
             f"4 váltás szóló 400 Hz-nél: csúcs {peak:.4f} → {p2:.4f}, legnagyobb lépés {step:.5f} → {s2:.5f} (megengedett {step * 1.05 + fade:.5f})")


def main():
    base, lat0, n = av.measure("dac_a")
    ml.check(n >= 3 and abs(base) < 60, f"viszonyítás közvetlenül a DAC A-ra: {lat0 + base:.0f} ms ({n} jel)")
    eng = av.Engine()
    subprocess.run(["pw-metadata", "-n", "settings", "0", "clock.allowed-rates", "[ 44100 48000 88200 96000 ]"], capture_output=True)

    def case(name, ups, *msgs, tol=25.0, short=False):
        eng.send(*msgs)
        bg = av.Silence()                       # a híd csak szóló hangnál fut
        time.sleep(1.5)
        eng.send({"type": "set_audio_opts", "opts": ups})
        time.sleep(9.0)
        shown = Shown()
        off, lat, cnt = av.measure("aqulify_sink", seconds=9.0)
        shown.stop(); bg.stop()
        real = (lat + off) - (lat0 + base)
        rows = shown.rows
        if cnt < 3 or not rows:
            ml.check(False, f"{name}: nincs mérés ({cnt} jel, {len(rows)} állapot)"); return
        tot = [a + b + (c or 0.0) for _, a, b, c, _, _ in rows]
        _, a, b, c, conv, rate = rows[-1]
        ml.check(abs(tot[-1] - real) <= tol and max(tot) - min(tot) <= 15.0 and shown.short == short,
                 f"{name}: valódi {real:.0f} ms, a kártyán {tot[-1]:.0f} ms (modulok {a:.0f} + Minden hang {b:.0f} + kimenet "
                 f"{'?' if c is None else f'{c:.0f}'}; ingadozás {max(tot) - min(tot):.1f}), {conv} → {rate} Hz, {cnt} jel")

    OFF = {"upsampleRule": 0, "upsampleSystemAudio": False}
    case("kikapcsolt lánc, felmintavételezés nélkül", OFF, *av.OFF)
    case("nagy késésű lánc, felmintavételezés nélkül", OFF, *av.BIG)
    case("nagy késésű lánc, FFT64 Köztes ×2 (a bejelentett beállítás)", {**UPS, "upsampleEngine": 1, "upsamplePreset": 1, "upsamplePhase": 25.0}, *av.BIG)
    case("nagy késésű lánc, libsoxr Lineáris ×2", {**UPS, "upsampleEngine": 0, "upsamplePreset": 0, "upsamplePhase": 50.0}, *av.BIG)
    case("minden modul a leghosszabb módjában, FFT64 Köztes ×2", {**UPS, "upsampleEngine": 1, "upsamplePreset": 1, "upsamplePhase": 25.0}, *av.ALL)
    fft = {**UPS, "upsampleEngine": 1, "upsamplePreset": 1, "upsamplePhase": 25.0}
    case("Mindig rövid mód: rövid lánc és rövid híd, FFT64 Köztes ×2 helyett", fft, *av.BIG,
         {"type": "set_live_cap_mode", "mode": "short"}, short=True)
    switching(eng, fft)
    print("\n%s (%d hiba)" % ("SIKERTELEN" if ml.fails else "MINDEN ÉLŐ TESZT SIKERES", ml.fails))
    return 1 if ml.fails else 0


if __name__ == "__main__":
    sys.exit(main())
