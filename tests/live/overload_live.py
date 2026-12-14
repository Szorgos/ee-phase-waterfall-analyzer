#!/usr/bin/env python3
"""
Túlterhelés-érzékelés, élő kontrollpróba (3a-2): magas beállítás, terhelés nélkül nincs javaslat.
Indítás: AQ_ENGINE_PORT=<saját port> tests/live/overload_live.sh <build>
        (a keret: tests/live/multiout_live.sh, elszigetelt PipeWire null-nyelőkkel; hang nem szól)

Menet (--control):
  0. A SAJÁT, új motor válaszol: a porton a keret által indított PID figyel, a futtatható fájl a megadott buildé, az
     állapotban megvan a loadAdvisor.phase (csak az új buildben létezik), és fut az aq-loadwatch szál.
  1. Lejátszó-út: generált 48 kHz-es próbajel, felmintavételezés FFT-DD motorral, 32 biten, a kimenet legnagyobb
     mintavételére (legfeljebb 384 kHz).
  2. Élő út: külső hangfolyam (pw-play) az Aqulify eszközre, bekapcsolt rendszerhang-felmintavételezéssel.
  A status üzeneteket végig gyűjti (500 ms), a motor CPU-idejét a /proc/<pid> alól olvassa (folyamat és szálak).

Elvárás: a phase soha nem overload, a warn végig hamis, a step végig none; a reserve.decoder (1.) és a reserve.bridge
(2.) megjelenik 0 és 1 között; minden üzenet érvényes JSON, a 12 régi mező megvan és a régi sorrendben áll; nincs
tiltott kulcs; a hibajelentés állapotfájljában megvan az engine.load objektum.
A watch állapot nem hiba (más munkamenetek terhelése elkésett periódust okozhat): a helye és a száma a kimenetbe kerül.
"""
import argparse, json, os, statistics, struct, subprocess, sys, threading, time, wave

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import upsample_live as ul  # noqa: E402  (set_opts, WS, PORT)

WORK = os.environ.get("AQ_WORK", "/tmp")
PID = os.environ.get("AQ_ENGINE_PID", "")
LEGACY = ["cpu", "sustainedSec", "threshold", "underruns", "recentUnderruns", "warn", "step", "cores", "threads",
          "dspBypassed", "affinity", "coreApplied"]
NEW = ["phase", "where", "badSec30", "reserve", "sustained", "helperFallback"]
FORBIDDEN = ["v", "options", "applied", "appliedAt", "observeSec", "active", "why", "stepText", "preloadHint"]
fails = 0


def check(ok, text):
    global fails
    print(("  [OK]   " if ok else "  [HIBA] ") + text, flush=True)
    if not ok:
        fails += 1


def info(text):
    print("  " + text, flush=True)


def load_snapshot(label):
    try:
        la = open("/proc/loadavg").read().split()[:3]
    except OSError:
        la = ["?", "?", "?"]
    print(f"[terhelés] {label}: loadavg {' '.join(la)}, magok: {os.cpu_count()}", flush=True)
    try:
        out = subprocess.run(["ps", "-eo", "pcpu,args", "--sort=-pcpu"], capture_output=True, text=True, timeout=5).stdout
        for line in out.splitlines()[:6]:
            print("    " + line[:110])
    except Exception as e:  # noqa: BLE001
        print("    ps:", e)


def make_wav(path, sr, seconds, amp=0.1):
    """1 kHz-es szinusz, sztereó, 16 bit. A 10 periódusnyi blokkot ismétli (a 44,1 és a 48 kHz-en is egész minta)."""
    import math
    block_n = sr // 100
    block = bytearray(block_n * 4)
    for i in range(block_n):
        s = int(round(amp * math.sin(2.0 * math.pi * 1000.0 * i / sr) * 32767.0))
        struct.pack_into("<hh", block, i * 4, s, s)
    with wave.open(path, "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes(bytes(block) * int(seconds * 100))


def proc_cpu_ticks(pid):
    """A folyamat és a szálai eddigi CPU-ideje (utime + stime, óraütésben), szálnév szerint összegezve."""
    def parse(path):
        data = open(path).read()
        rest = data[data.rindex(")") + 2:].split()
        return int(rest[11]) + int(rest[12])
    total = parse(f"/proc/{pid}/stat")
    threads = {}
    try:
        for tid in os.listdir(f"/proc/{pid}/task"):
            try:
                name = open(f"/proc/{pid}/task/{tid}/comm").read().strip()
                threads[name] = threads.get(name, 0) + parse(f"/proc/{pid}/task/{tid}/stat")
            except OSError:
                pass
    except OSError:
        pass
    return total, threads


def cpu_report(label, before, after, wall):
    hz = os.sysconf("SC_CLK_TCK")
    tot = (after[0] - before[0]) / hz
    print(f"[CPU] {label}: a motor folyamatának CPU-ideje {tot:.2f} s / {wall:.1f} s falióra = "
          f"{100.0 * tot / max(wall, 1e-9):.1f} % egy magra vetítve (mérés: /proc/<pid>/stat utime + stime)", flush=True)
    deltas = sorted(((after[1].get(n, 0) - before[1].get(n, 0)) / hz, n) for n in after[1])
    for sec, name in reversed(deltas[-6:]):
        if sec > 0:
            print(f"    szál {name:<16} {sec:6.2f} s  ({100.0 * sec / max(wall, 1e-9):5.1f} %)")


class Collector(threading.Thread):
    """Egy tartós kapcsolaton gyűjti a motor üzeneteit; a status üzeneteket szakaszcímkével menti."""

    def __init__(self):
        super().__init__(daemon=True)
        self.ws = ul.WS(ul.PORT)
        self.ws.send({"type": "hello", "client": "overload_live"})
        self.ws.send({"type": "subscribe", "spectrum": 0})
        self.label = "indulás"
        self.status = []      # (idő, címke, nyers szöveg, elemzett objektum)
        self.text_frames = 0
        self.bad_json = 0
        self.types = {}
        self.stop_flag = False
        self.error = None

    def run(self):
        try:
            while not self.stop_flag:
                op, payload = self.ws.recv()
                if op != 1:
                    continue
                self.text_frames += 1
                raw = payload.decode("utf-8", errors="replace")
                try:
                    m = json.loads(raw)
                except Exception:  # noqa: BLE001
                    self.bad_json += 1
                    continue
                t = m.get("type", "?")
                self.types[t] = self.types.get(t, 0) + 1
                if t == "status":
                    self.status.append((time.time(), self.label, raw, m))
        except Exception as e:  # noqa: BLE001
            if not self.stop_flag:
                self.error = repr(e)

    def last(self):
        return self.status[-1][3] if self.status else {}

    def close(self):
        self.stop_flag = True
        try:
            self.ws.s.close()
        except OSError:
            pass


def wait_for(pred, seconds, step=0.25):
    end = time.time() + seconds
    while time.time() < end:
        v = pred()
        if v:
            return v
        time.sleep(step)
    return pred()


def verify_own_engine(col):
    print("[0] A saját, új motor válaszol", flush=True)
    alive = PID.isdigit() and os.path.exists(f"/proc/{PID}")
    check(alive, f"a keret által indított motor fut (PID {PID})")
    if not alive:
        return False
    exe = os.readlink(f"/proc/{PID}/exe")
    info(f"a motor futtatható fájlja: {exe}")
    out = subprocess.run(["ss", "-ltnpH"], capture_output=True, text=True, timeout=5).stdout
    mine = [ln for ln in out.splitlines() if f":{ul.PORT} " in ln]
    owner_ok = bool(mine) and all(f"pid={PID}," in ln for ln in mine)
    check(owner_ok, f"a {ul.PORT}-es porton a saját motor figyel ({'; '.join(' '.join(ln.split()[3:]) for ln in mine) or 'nincs figyelő'})")
    foreign = [p for p in (47810, 47820, 47899) if p == ul.PORT]
    check(not foreign, f"a próba portja ({ul.PORT}) nem tiltott port")
    opts = ul.set_opts() or {}
    check(isinstance(opts.get("caps"), dict) and opts["caps"].get("upsample") is True,
          f"az audio_opts üzenetben megvan a caps ({opts.get('caps')})")
    st = wait_for(lambda: col.last() if "loadAdvisor" in col.last() else None, 10.0) or {}
    la = st.get("loadAdvisor", {})
    check("phase" in la, f"status.loadAdvisor.phase létezik (csak az új buildben): {la}")
    try:
        names = {open(f"/proc/{PID}/task/{t}/comm").read().strip() for t in os.listdir(f"/proc/{PID}/task")}
    except OSError:
        names = set()
    check("aq-loadwatch" in names, "a motorban fut az aq-loadwatch szál")
    return owner_ok and "phase" in la


def ordered_legacy(raw):
    """A 12 régi mező a régi sorrendben áll-e a loadAdvisor objektum elején (a nyers szövegben)."""
    p = raw.find('"loadAdvisor":{')
    if p < 0:
        return False
    pos = p + len('"loadAdvisor":{')
    first = True
    for k in LEGACY:
        want = ("" if first else ",") + f'"{k}":'
        if first:
            if not raw.startswith(want, pos):
                return False
            pos += len(want)
            first = False
        else:
            at = raw.find(want, pos)
            if at < 0:
                return False
            pos = at + len(want)
    tail = raw.find(',"phase":', pos)
    return tail >= 0 and all(raw.find(f',"{k}":', pos, tail) < 0 for k in NEW[1:])


def analyze(col, label, reserve_key, settle_sec=10.0):
    rows = [r for r in col.status if r[1] == label]
    print(f"[elemzés] {label}: {len(rows)} status üzenet", flush=True)
    check(len(rows) >= 20, f"{label}: elég status üzenet érkezett ({len(rows)})")
    if not rows:
        return
    las = [(t, raw, m.get("loadAdvisor")) for t, _, raw, m in rows]
    check(all(isinstance(la, dict) for _, _, la in las), f"{label}: minden status üzenetben van loadAdvisor objektum")
    las = [(t, raw, la) for t, raw, la in las if isinstance(la, dict)]
    check(all(all(k in la for k in LEGACY) for _, _, la in las), f"{label}: a 12 régi mező mindig megvan")
    check(all(ordered_legacy(raw) for _, raw, _ in las), f"{label}: a 12 régi mező a régi sorrendben, az újak utánuk")
    types_ok = all(isinstance(la["cpu"], (int, float)) and isinstance(la["warn"], bool) and isinstance(la["step"], str)
                   and isinstance(la["threads"], int) and isinstance(la["coreApplied"], int)
                   and isinstance(la["dspBypassed"], bool) and isinstance(la["affinity"], bool) for _, _, la in las)
    check(types_ok, f"{label}: a régi mezők típusa a régi")
    known = set(LEGACY) | set(NEW)
    extra = sorted({k for _, _, la in las for k in la if k not in known})
    check(not extra, f"{label}: csak ismert kulcsok ({extra or 'nincs idegen'})")
    forb = sorted({k for _, _, la in las for k in la if k in FORBIDDEN})
    check(not forb, f"{label}: nincs tiltott kulcs ({forb or 'nincs'})")
    phases = {}
    for _, _, la in las:
        phases[la.get("phase")] = phases.get(la.get("phase"), 0) + 1
    info(f"phase-eloszlás: {phases}")
    check(set(phases) <= {"ok", "watch", "overload"}, f"{label}: a phase mindig ok / watch / overload")
    check("overload" not in phases, f"{label}: a phase soha nem overload")
    check(all(la["warn"] is False for _, _, la in las), f"{label}: a warn végig hamis")
    check(all(la["step"] == "none" for _, _, la in las), f"{label}: a step végig none")
    watch = [la for _, _, la in las if la.get("phase") == "watch"]
    if watch:
        wh = {}
        for la in watch:
            wh[la.get("where", "(nincs)")] = wh.get(la.get("where", "(nincs)"), 0) + 1
        info(f"watch: {len(watch)} üzenet, hely szerint {wh}, legnagyobb badSec30 = {max(la.get('badSec30', 0) for la in watch)}, "
             f"sustained: {sum(1 for la in watch if la.get('sustained'))} üzenetben")
    t0 = rows[0][0] + settle_sec
    vals = {"decoder": [], "bridge": [], "dsp": []}
    after = 0
    res_ok = True
    for t, _, la in las:
        r = la.get("reserve")
        if r is not None:
            res_ok = res_ok and isinstance(r, dict) and bool(r) and set(r) <= set(vals) and \
                all(isinstance(v, (int, float)) and 0.0 <= v <= 1.0 for v in r.values())
        if t < t0:
            continue
        after += 1
        for k, v in (r or {}).items():
            if k in vals:
                vals[k].append(v)
    check(res_ok, f"{label}: a reserve mindig nem üres objektum, csak decoder / bridge / dsp, 0 és 1 között")
    got = vals[reserve_key]
    check(after > 0 and len(got) >= 0.8 * after,
          f"{label}: a reserve.{reserve_key} megjelenik a beállás után ({len(got)} / {after} üzenetben)")
    for k, v in vals.items():
        if v:
            info(f"reserve.{k}: legkisebb {min(v):.2f}, medián {statistics.median(v):.2f}, legnagyobb {max(v):.2f} "
                 f"({len(v)} minta; hányad = szál-CPU-idő / hangidő, 1 s-os ütem)")
    lat = [(m.get("liveUpsample") or {}) for _, _, _, m in rows]
    lat = [x for x in lat if x.get("active")]
    if lat:
        ms = [float(x.get("latencyMs", 0.0)) for x in lat]
        info(f"a híd késleltetése (latencyMs): első {ms[0]:.0f}, legkisebb {min(ms):.0f}, legnagyobb {max(ms):.0f}, "
             f"utolsó {ms[-1]:.0f}; a híd alulcsordulásai: {lat[0].get('underruns')} -> {lat[-1].get('underruns')}; "
             f"drift: {lat[-1].get('driftPpm')} ppm")
    info(f"utolsó loadAdvisor: {json.dumps(las[-1][2], ensure_ascii=False)}")


def control(player_sec, live_sec, live_max_rate, live_engine):
    load_snapshot("a próba előtt")
    col = Collector()
    col.start()
    if not verify_own_engine(col):
        print("A saját motor nem igazolható: a próba megáll (idegen motorra nem mérünk).")
        col.close()
        return 1

    print(f"[1] Lejátszó-út: 48 kHz -> a kimenet legnagyobb mintavétele (legfeljebb 384 kHz), FFT-DD, 32 bit, {player_sec} s", flush=True)
    wav = os.path.join(WORK, "overload_48k.wav")
    make_wav(wav, 48000, player_sec + 30)
    ul.set_opts(rateMode="follow", keepAwake=False, loadAdvisor=True, upsampleRule=3, upsampleMaxRate=384000,
                upsampleEngine=2, upsamplePreset=4, upsamplePassbandEnd=0.997, upsamplePrecision=32,
                upsampleSystemAudio=False, upsampleThreads=0)
    ws = ul.WS(ul.PORT)
    ws.send({"type": "hello", "client": "overload_live"})
    ws.send({"type": "player_open", "path": wav})
    up = wait_for(lambda: (lambda u: u if u.get("active") and u.get("processedFrames", 0) > 0 else None)(
        col.last().get("upsample", {})), 20.0) or col.last().get("upsample", {})
    check(up.get("active") is True and up.get("srcRate") == 48000 and up.get("targetRate", 0) >= 352800,
          f"a lejátszó felmintavételez: {up}")
    col.label = "lejátszó-út"
    c0, t0 = proc_cpu_ticks(PID), time.time()
    time.sleep(player_sec)
    c1, t1 = proc_cpu_ticks(PID), time.time()
    col.label = "átmenet"
    up2 = col.last().get("upsample", {})
    check(up2.get("active") is True and up2.get("processedFrames", 0) > up.get("processedFrames", 0),
          f"a lejátszás végig ment (processedFrames {up.get('processedFrames')} -> {up2.get('processedFrames')}, "
          f"cél {up2.get('targetRate')} Hz, tényleges DAC-ráta {up2.get('actualDacRate')} Hz)")
    cpu_report("lejátszó-út", c0, c1, t1 - t0)
    ws.send({"type": "player_stop"})
    time.sleep(0.5)
    ws.s.close()
    analyze(col, "lejátszó-út", "decoder")

    print(f"[2] Élő út: külső 48 kHz-es hangfolyam az Aqulify eszközre, rendszerhang-felmintavételezés "
          f"(motor {live_engine}, 32 bit, legfeljebb {live_max_rate} Hz), {live_sec} s", flush=True)
    wav2 = os.path.join(WORK, "overload_live_48k.wav")
    make_wav(wav2, 48000, live_sec + 40)
    ul.set_opts(rateMode="follow", keepAwake=False, loadAdvisor=True, upsampleRule=3, upsampleMaxRate=live_max_rate,
                upsampleEngine=live_engine, upsamplePreset=4, upsamplePassbandEnd=0.997, upsamplePrecision=32,
                upsampleSystemAudio=True)
    time.sleep(1.0)
    p = subprocess.Popen(["pw-play", "--target", "aqulify_sink", wav2], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        lu = wait_for(lambda: (lambda x: x if x.get("active") and x.get("ownEngine") else None)(
            col.last().get("liveUpsample", {})), 15.0) or col.last().get("liveUpsample", {})
        check(lu.get("active") is True and lu.get("ownEngine") is True and lu.get("targetRate", 0) > lu.get("srcRate", 1 << 30),
              f"a rendszerhang felmintavételezése a saját motorral megy: {lu}")
        col.label = "élő út"
        c0, t0 = proc_cpu_ticks(PID), time.time()
        time.sleep(live_sec)
        c1, t1 = proc_cpu_ticks(PID), time.time()
        col.label = "vége"
        lu2 = col.last().get("liveUpsample", {})
        check(lu2.get("active") is True and lu2.get("ownEngine") is True, f"az élő út végig aktív maradt: {lu2}")
        cpu_report("élő út", c0, c1, t1 - t0)
    finally:
        p.terminate()
        try:
            p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            p.kill()
    analyze(col, "élő út", "bridge")

    print("[3] Minden üzenet érvényes JSON; a hibajelentés állapotfájlja", flush=True)
    check(col.error is None, f"a gyűjtő kapcsolat végig élt ({col.error})")
    check(col.bad_json == 0 and col.text_frames > 0,
          f"minden szöveges üzenet érvényes JSON ({col.text_frames} üzenet, {col.bad_json} hibás; típusok: {col.types})")
    state_path = os.path.join(os.environ.get("XDG_CONFIG_HOME", ""), "aqulify", "diag", "state.json")
    st = None
    for _ in range(30):  # az állapotfájl 10 s-onként íródik
        try:
            with open(state_path, "r", encoding="utf-8") as f:
                st = json.load(f)
            if "load" in ((st.get("sections") or {}).get("engine") or {}):
                break
        except Exception:  # noqa: BLE001
            st = None
        time.sleep(0.5)
    load = (((st or {}).get("sections") or {}).get("engine") or {}).get("load")
    check(isinstance(load, dict), f"az állapotfájl engine szakaszában megvan a load objektum ({state_path})")
    if isinstance(load, dict):
        keys = {"phase", "bad_sec30", "player_underruns", "late_periods", "bridge_lag_frames", "bridge_overrun_frames",
                "bridge_in_frames", "helper_stops", "helper_fallback", "ratio"}
        check(keys <= set(load) and set(load) <= keys | {"where"}, f"a load objektum kulcsai a rögzítettek: {sorted(load)}")
        info(f"engine.load: {json.dumps(load, ensure_ascii=False)}")
    ul.set_opts(rateMode="system", upsampleRule=0, upsampleSystemAudio=False, upsampleEngine=0, upsamplePreset=1,
                upsamplePrecision=28, upsampleMaxRate=0)
    col.close()
    load_snapshot("a próba után")
    print(f"\n{('SIKERTELEN' if fails else 'MINDEN ELLENŐRZÉS SIKERES')} ({fails} hiba)")
    return 1 if fails else 0


def main():
    ap = argparse.ArgumentParser(description="Túlterhelés-érzékelés: élő kontrollpróba")
    ap.add_argument("--control", action="store_true", help="kontrollpróba: magas beállítás, terhelés nélkül nincs javaslat")
    ap.add_argument("--player-sec", type=int, default=120)
    ap.add_argument("--live-sec", type=int, default=60)
    ap.add_argument("--live-max-rate", type=int, default=192000)
    ap.add_argument("--live-engine", type=int, default=0, help="0: libsoxr, 1: FFT64, 2: FFT-DD")
    a = ap.parse_args()
    if not a.control:
        print("NINCS MEGVALÓSÍTVA: csak a --control próba létezik (a túlterheléses próbák a 3b és az 5. lépés részei).")
        return 2
    return control(a.player_sec, a.live_sec, a.live_max_rate, a.live_engine)


if __name__ == "__main__":
    sys.exit(main())
