#!/usr/bin/env python3
"""
Túlterhelés-érzékelés, élő próbák elszigetelt motorral: kontrollpróba (3a-2) és beavatkozás (3b).
Indítás: AQ_ENGINE_PORT=<saját port> tests/live/overload_live.sh <build> [--intervene …]
        (a keret: tests/live/multiout_live.sh, elszigetelt PipeWire null-nyelőkkel; hang nem szól)

Beavatkozás (--intervene; a terv 6.2 pontjának 4–6. próbája): valódi saját túlterhelés kell hozzá, amit egy gyors
gép rendes buildje nem ad. A próba ezért lassú motorral fut: a motor optimalizálás nélküli (-O0) buildjével (gyenge
gép utánzása); a <build> ilyenkor ennek a mappája. Menet: túlterhelés a lejátszó-úton -> hibás kérések (not_offered)
-> load_advisor_apply -> observe -> resolved -> bezárás -> kézi váltás -> load_advisor_undo -> snoozed.
Szünet (--pause; bármelyik build): szünetelő forrás (aq_pause_player) -> nincs javaslat, nincs védőháló.
Védőháló (--safety; bármelyik build): a híd feldolgozó szálát a próba kiéhezteti (egy magra köti, 19-es nice, mellé egy
pörgő folyamat ugyanarra a magra) -> liveUpsample.safetyOff -> a terhelés megszűnik -> live_upsample_retry -> újraindul.
Távoli, nem admin kliens elutasítását (error remote) a test_core ellenőrzi valódi távoli figyelővel; itt nincs távoli út.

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
import argparse, json, os, signal, socket, statistics, struct, subprocess, sys, threading, time, wave

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import upsample_live as ul  # noqa: E402  (set_opts, WS, PORT)

WORK = os.environ.get("AQ_WORK", "/tmp")
PID = os.environ.get("AQ_ENGINE_PID", "")
LEGACY = ["cpu", "sustainedSec", "threshold", "underruns", "recentUnderruns", "warn", "step", "cores", "threads",
          "dspBypassed", "affinity", "coreApplied"]
NEW = ["v", "phase", "where", "badSec30", "reserve", "sustained", "helperFallback", "options", "applied", "appliedAt",
       "observeSec"]
# Soha ki nem mehető kulcsok: a telefonos app foglalt nevei (terv 5.4) és a belső jelző.
FORBIDDEN = ["active", "why", "stepText", "preloadHint", "la_action"]
STEPS = ["two_threads", "engine", "max_rate", "live_off", "tier", "upsample_off", "preload"]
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
    # A régi mezők után a képességjelző, majd a phase jön; más új mező nem ékelődik közéjük.
    tail = raw.find(',"v":2,"phase":', pos)
    return tail >= 0 and all(raw.find(f',"{k}":', pos, tail) < 0 for k in NEW[2:])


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
    check(all(la.get("v") == 2 for _, _, la in las), f"{label}: a képességjelző (v: 2) minden üzenetben megvan")
    stray = sorted({k for _, _, la in las for k in ("options", "applied", "appliedAt", "observeSec") if k in la})
    check(not stray, f"{label}: javaslat és könnyítés nélkül nincs options / applied / observeSec ({stray or 'nincs'})")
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


# =====================================================================================================================
# Beavatkozás (3b): a terv 6.2 pontjának 4–6. próbája
# =====================================================================================================================

OPT_KEYS = ("upsampleRule", "upsampleEngine", "upsampleSystemAudio", "upsamplePreset", "upsamplePrecision",
            "upsampleThreads", "upsampleMaxRate", "preload", "loadAdvisor")


def request(msg, timeout=8.0):
    """Egy kérés friss kapcsolaton. A válasz az első audio_opts vagy error üzenet; None, ha a határidőig nem jött."""
    try:
        ws = ul.WS(ul.PORT)
    except OSError:
        return None
    try:
        ws.send({"type": "hello", "client": "overload_live"})
        ws.send(msg)
        end = time.time() + timeout
        while time.time() < end:
            ws.s.settimeout(max(0.1, end - time.time()))
            op, payload = ws.recv()
            if op != 1:
                continue
            try:
                m = json.loads(payload)
            except Exception:  # noqa: BLE001
                continue
            if m.get("type") in ("audio_opts", "error"):
                return m
    except (socket.timeout, EOFError, OSError):
        return None
    finally:
        try:
            ws.s.close()
        except OSError:
            pass
    return None


def is_error(rep, reason):
    return rep == {"type": "error", "error": "load_advisor", "reason": reason}


def adv(col):
    return col.last().get("loadAdvisor") or {}


def live_state(col):
    return col.last().get("liveUpsample") or {}


def wait_phase(col, phases, seconds):
    return wait_for(lambda: adv(col) if adv(col).get("phase") in phases else None, seconds)


def advisor_rows(col, since):
    return [m.get("loadAdvisor") for t, _, _, m in col.status if t >= since and isinstance(m.get("loadAdvisor"), dict)]


def opts_view(msg):
    """Az audio_opts üzenet terhelést érintő mezői (az üzenetben az `opts` objektum alatt állnak)."""
    o = (msg or {}).get("opts")
    if not isinstance(o, dict):
        o = msg or {}
    return {k: o.get(k) for k in OPT_KEYS}


def snapshot_file():
    """A tanácsadó pillanatkép-fájlja (load_advisor.json): (útvonal, a bejegyzések azonosítói vagy None, ha nincs / hibás)."""
    path = os.path.join(os.environ.get("XDG_CONFIG_HOME", ""), "aqulify", "load_advisor.json")
    try:
        with open(path, "r", encoding="utf-8") as f:
            data = json.load(f)
        return path, [e.get("id") for e in data.get("entries", [])]
    except Exception:  # noqa: BLE001
        return path, None


def step_text(step):
    return json.dumps(step, ensure_ascii=False)


def opts_reflect(step, msg):
    """A lépés beírt értéke megjelent-e a hangopciókban (None: ennél a lépésnél nincs mit nézni)."""
    opts = opts_view(msg)
    sid = step.get("id")
    if sid == "two_threads":
        return opts.get("upsampleThreads") == 2
    if sid == "engine":
        return opts.get("upsampleEngine") == step.get("to")
    if sid == "max_rate":
        return opts.get("upsampleMaxRate") == step.get("to")
    if sid == "live_off":
        return opts.get("upsampleSystemAudio") is False
    if sid == "upsample_off":
        return opts.get("upsampleRule") == 0
    if sid == "preload":
        return opts.get("preload") is True
    return None


def final_protocol_checks(col, label):
    """A teljes futás üzenetei: érvényes JSON, csak ismert kulcsok, nincs foglalt név, a képességjelző mindig megvan."""
    rows = [m.get("loadAdvisor") for _, _, _, m in col.status if isinstance(m.get("loadAdvisor"), dict)]
    check(col.error is None, f"{label}: a gyűjtő kapcsolat végig élt ({col.error})")
    check(col.bad_json == 0 and col.text_frames > 0,
          f"{label}: minden szöveges üzenet érvényes JSON ({col.text_frames} üzenet, {col.bad_json} hibás)")
    known = set(LEGACY) | set(NEW)
    extra = sorted({k for la in rows for k in la if k not in known})
    forb = sorted({k for la in rows for k in la if k in FORBIDDEN})
    check(not extra and not forb, f"{label}: a loadAdvisor csak ismert kulcsokat ad, foglalt nevet nem (idegen: {extra}, tiltott: {forb})")
    check(bool(rows) and all(la.get("v") == 2 for la in rows), f"{label}: a képességjelző (v: 2) minden üzenetben megvan ({len(rows)} üzenet)")
    bad_steps = sorted({str(s.get("id")) for la in rows for key in ("options", "applied") for s in (la.get(key) or [])
                        if s.get("id") not in STEPS})
    check(not bad_steps, f"{label}: az options / applied csak a hét rögzített lépést tartalmazza ({bad_steps or 'rendben'})")
    phases = {}
    for la in rows:
        phases[la.get("phase")] = phases.get(la.get("phase"), 0) + 1
    info(f"phase-eloszlás a teljes futásban: {phases}")
    alive = PID.isdigit() and os.path.exists(f"/proc/{PID}")
    check(alive, f"{label}: a motor a próba végén is fut (PID {PID})")


def intervene(overload_wait, max_steps, manual_change):
    """6.2 / 4.: valódi saját túlterhelés a lejátszó-úton -> hibás kérések -> alkalmazás -> figyelés -> megoldva ->
    bezárás -> kézi váltás -> visszavonás -> „Most nem”. Lassú (gyenge gépet utánzó) motorbuild kell hozzá."""
    load_snapshot("a próba előtt")
    col = Collector()
    col.start()
    if not verify_own_engine(col):
        print("A saját motor nem igazolható: a próba megáll (idegen motorra nem mérünk).")
        col.close()
        return 1

    print("[1] Saját túlterhelés a lejátszó-úton: 48 -> 384 kHz, FFT-DD, 32 bit, egy szál", flush=True)
    wav = os.path.join(WORK, "overload_intervene_48k.wav")
    make_wav(wav, 48000, 480)
    ul.set_opts(rateMode="follow", keepAwake=False, loadAdvisor=True, upsampleRule=3, upsampleMaxRate=384000,
                upsampleEngine=2, upsamplePreset=4, upsamplePassbandEnd=0.997, upsamplePrecision=32,
                upsampleSystemAudio=False, upsampleThreads=1, preload=False)
    opts0 = ul.set_opts() or {}
    info(f"kiinduló beállítás: {opts_view(opts0)}")
    check(opts_view(opts0).get("upsampleEngine") == 2 and opts_view(opts0).get("upsampleMaxRate") == 384000
          and opts_view(opts0).get("upsampleThreads") == 1, "a kiinduló beállítás visszaolvasva a kért (FFT-DD, 384 kHz, egy szál)")
    snap_path, snap0 = snapshot_file()
    check(not snap0, f"indulás: nincs érvényben könnyítés (pillanatkép: {snap0})")
    ctl = ul.WS(ul.PORT)
    ctl.send({"type": "hello", "client": "overload_live"})
    ctl.send({"type": "player_open", "path": wav})
    t_play = time.time()
    up = wait_for(lambda: (lambda u: u if u.get("active") else None)(col.last().get("upsample", {})), 30.0) \
        or col.last().get("upsample", {})
    check(up.get("active") is True and up.get("targetRate") == 384000, f"a lejátszó felmintavételez: {up}")
    col.label = "túlterhelés"
    la = wait_for(lambda: adv(col) if adv(col).get("phase") == "overload" and adv(col).get("options") else None, overload_wait)
    if not la:
        la = adv(col)
        check(False, f"a túlterhelés {overload_wait} s alatt nem jött létre (ez a gép ehhez a buildhez túl gyors): {la}")
        info("A beavatkozás próbájához lassabb motor kell (pl. -O0 és műszerezett build); a próba itt megáll.")
        ctl.send({"type": "player_stop"})
        col.close()
        print(f"\nSIKERTELEN ({fails} hiba)")
        return 1
    info(f"túlterhelés {time.time() - t_play:.0f} s lejátszás után: {json.dumps(la, ensure_ascii=False)}")
    check(la.get("where") in ("decoder", "mixed"), f"a hely a saját átalakítás (decoder; más terhelés mellett mixed): {la.get('where')}")
    ids = [s.get("id") for s in la["options"]]
    check(all(i in STEPS for i in ids) and len(set(ids)) == len(ids), f"a javaslatok a rögzített lépések, ismétlés nélkül: {ids}")
    check("applied" not in la and "observeSec" not in la, "javaslat mellett még nincs applied / observeSec")

    print("[2] Hibás kérések: semmi nem változik", flush=True)
    check(is_error(request({"type": "load_advisor_apply", "id": "nincs_ilyen"}), "not_offered"), "ismeretlen lépés: not_offered")
    check(is_error(request({"type": "load_advisor_apply"}), "not_offered"), "azonosító nélkül: not_offered")
    missing = next((s for s in STEPS if s not in ids), None)
    if missing:
        msg = {"type": "load_advisor_apply", "id": missing}
        if missing == "engine":
            msg["to"] = 0
        elif missing == "max_rate":
            msg["to"] = 96000
        elif missing == "tier":
            msg["to"] = "low"
        check(is_error(request(msg), "not_offered"), f"a most nem ajánlott lépés ({missing}): not_offered")
    valued = next((s for s in la["options"] if s.get("id") in ("engine", "max_rate")), None)
    if valued:
        wrong = 7 if valued["id"] == "engine" else 12345
        other = ({0, 1, 2} - {valued.get("from"), valued.get("to")}).pop() if valued["id"] == "engine" else \
            (96000 if valued.get("to") != 96000 else 192000)
        check(is_error(request({"type": "load_advisor_apply", "id": valued["id"], "to": wrong}), "not_offered"),
              f"érvénytelen érték ({valued['id']} to {wrong}): not_offered")
        check(is_error(request({"type": "load_advisor_apply", "id": valued["id"], "to": other}), "not_offered"),
              f"érvényes, de nem az ajánlott érték ({valued['id']} to {other}, ajánlott {valued.get('to')}): not_offered (M1)")
        check(is_error(request({"type": "load_advisor_apply", "id": valued["id"]}), "not_offered"),
              f"érték nélkül ({valued['id']}): not_offered")
        check(is_error(request({"type": "load_advisor_apply", "id": valued["id"], "to": str(valued.get("to"))}), "not_offered"),
              f"szövegként küldött érték ({valued['id']}): not_offered")
    else:
        info("NINCS LEFEDVE ebben a futásban: értéket hordozó (engine / max_rate) lépés nem volt a javaslatok között")
    check(is_error(request({"type": "load_advisor_undo"}), "not_offered"), "visszavonás, amikor nincs mit: not_offered")
    check(is_error(request({"type": "live_upsample_retry"}), "not_offered"), "live_upsample_retry, amikor a védőháló nem tilt: not_offered")
    opts1 = ul.set_opts() or {}
    check(opts_view(opts1) == opts_view(opts0), "a hibás kérések után a hangopciók változatlanok")
    check("applied" not in adv(col) and snapshot_file()[1] in (None, []), "a hibás kérések után nincs applied, és a pillanatkép üres")

    print("[3] Alkalmazás: az első (ajánlott) lépés, amíg az akadozás meg nem szűnik", flush=True)
    done_steps = []
    resolved = None
    for rnd in range(1, max_steps + 1):
        la = wait_for(lambda: adv(col) if adv(col).get("phase") == "overload" and adv(col).get("options") else None, 90.0)
        if not la:
            check(False, f"{rnd}. kör: nincs alkalmazható javaslat ({adv(col)})")
            break
        step = la["options"][0]
        msg = {"type": "load_advisor_apply", "id": step["id"]}
        if "to" in step:
            msg["to"] = step["to"]
        col.label = f"alkalmazás {rnd}"
        t_apply = time.time()
        rep = request(msg)
        ok_rep = isinstance(rep, dict) and rep.get("type") == "audio_opts"
        check(ok_rep, f"{rnd}. kör: load_advisor_apply {step_text(step)} -> audio_opts válasz ({(rep or {}).get('type')}, "
                      f"{(rep or {}).get('reason', '')})")
        if not ok_rep:
            break
        refl = opts_reflect(step, rep)
        check(refl is not False, f"{rnd}. kör: a válasz hangopcióiban a lépés értéke áll ({opts_view(rep)})")
        if rnd == 1:
            rep2 = request(msg)
            check(is_error(rep2, "busy") or is_error(rep2, "not_offered"),
                  f"ugyanaz a kérés azonnal még egyszer: elutasítva ({(rep2 or {}).get('reason')}; alkalmazás közben busy, utána not_offered)")
        ob = wait_phase(col, ("observe",), 25.0)
        seen = [r.get("phase") for r in advisor_rows(col, t_apply)]
        check(ob is not None, f"{rnd}. kör: a futó adatfolyam átvette a lépést, a figyelés elindult (phase-sor: {sorted(set(seen))})")
        if ob is None:
            info(f"utolsó állapot: {adv(col)}")
            break
        info(f"applying látszott: {'igen' if 'applying' in seen else 'nem (1 s-nál rövidebb volt)'}; "
             f"átállás {time.time() - t_apply:.1f} s; {json.dumps(ob, ensure_ascii=False)}")
        done_steps.append(step)
        ap_ids = [s.get("id") for s in ob.get("applied") or []]
        check(ap_ids == [s["id"] for s in done_steps], f"{rnd}. kör: applied = az eddigi lépések, sorrendben ({ap_ids})")
        last_ap = (ob.get("applied") or [{}])[-1]
        check(all(last_ap.get(k) == step.get(k) for k in ("from", "to") if k in step),
              f"{rnd}. kör: az applied elem from / to értéke a javaslaté ({step_text(last_ap)})")
        check(isinstance(ob.get("appliedAt"), int) and abs(ob["appliedAt"] - time.time()) < 300,
              f"{rnd}. kör: appliedAt mostani időbélyeg ({ob.get('appliedAt')})")
        check(isinstance(ob.get("observeSec"), int) and 1 <= ob["observeSec"] <= 35 and "options" not in ob,
              f"{rnd}. kör: observe mellett observeSec 1 és 35 között, options nélkül ({ob.get('observeSec')})")
        upn = col.last().get("upsample", {})
        if step["id"] == "max_rate":
            check(upn.get("active") is True and upn.get("targetRate") == step.get("to"),
                  f"{rnd}. kör: a futó adatfolyam visszaolvasott célrátája az új ({upn.get('targetRate')} Hz)")
        elif step["id"] == "upsample_off":
            check(upn.get("active") is False, f"{rnd}. kör: a futó adatfolyamban már nincs felmintavételezés ({upn})")
        else:
            check(upn.get("active") is True, f"{rnd}. kör: a szám tovább szól a helyén, felmintavételezve ({upn})")
        _, snap = snapshot_file()
        check(snap == [s["id"] for s in done_steps], f"{rnd}. kör: a pillanatkép-fájlban ugyanez áll ({snap})")
        col.label = f"figyelés {rnd}"
        t_obs = time.time()
        end = wait_phase(col, ("resolved", "overload", "ok", "watch", "snoozed"), 80.0)
        osec = [r.get("observeSec") for r in advisor_rows(col, t_obs) if r.get("phase") == "observe" and "observeSec" in r]
        check(len(osec) >= 3 and all(a >= b for a, b in zip(osec, osec[1:])) and osec[-1] < osec[0],
              f"{rnd}. kör: az observeSec visszaszámol ({osec[:3]} … {osec[-3:]})")
        if end is None:
            check(False, f"{rnd}. kör: a figyelés 80 s alatt nem zárult le ({adv(col)})")
            break
        info(f"a figyelés vége {time.time() - t_obs:.0f} s után: {json.dumps(end, ensure_ascii=False)}")
        if end.get("phase") == "resolved":
            resolved = end
            break
        check(end.get("phase") == "overload", f"{rnd}. kör: ha a lépés kevés volt, újra javaslat jön (phase {end.get('phase')})")
    check(resolved is not None, f"az akadozás megszűnt, az állapot resolved ({len(done_steps)} lépés: {[s['id'] for s in done_steps]})")
    if resolved is None:
        ctl.send({"type": "player_stop"})
        final_protocol_checks(col, "beavatkozás")
        col.close()
        print(f"\nSIKERTELEN ({fails} hiba)")
        return 1
    check([s.get("id") for s in resolved.get("applied") or []] == [s["id"] for s in done_steps] and "options" not in resolved,
          "resolved: az applied megvan, options nincs")

    print("[4] Bezárás (9.8 K1): resolved állapotban a load_advisor_snooze bezár, nem 30 perces szünet", flush=True)
    col.label = "bezárás"
    rep = request({"type": "load_advisor_snooze"})
    check(isinstance(rep, dict) and rep.get("type") == "audio_opts", f"load_advisor_snooze -> audio_opts ({rep and rep.get('type')})")
    closed = wait_phase(col, ("ok", "watch", "snoozed", "overload"), 6.0) or adv(col)
    check(closed.get("phase") in ("ok", "watch"), f"a bezárás után a phase ok (nem snoozed): {closed.get('phase')}")
    check([s.get("id") for s in closed.get("applied") or []] == [s["id"] for s in done_steps],
          "bezárás után az applied megmarad (a könnyítés érvényben van, visszavonható)")

    print("[5] Kézi váltás, majd visszavonás: a kézzel átírt mező nem íródik vissza", flush=True)
    manual_key, manual_val, manual_id = None, None, None
    by_id = {s["id"]: s for s in done_steps}
    if not (manual_change or len(done_steps) >= 2):
        info("kézi váltás nélkül (egy lépés volt; a kézi váltás próbája: --manual-change)")
        want = [s["id"] for s in done_steps]
    elif "engine" in by_id:
        manual_key, manual_id = "upsampleEngine", "engine"
        manual_val = min({0, 1, 2} - {by_id["engine"].get("from"), by_id["engine"].get("to")})
    elif "max_rate" in by_id and by_id["max_rate"].get("to") != 96000:
        manual_key, manual_val, manual_id = "upsampleMaxRate", 96000, "max_rate"
    if manual_key:
        ul.set_opts(**{manual_key: manual_val})
        time.sleep(2.5)
        la = adv(col)
        left = [s.get("id") for s in la.get("applied") or []]
        want = [s["id"] for s in done_steps if s["id"] != manual_id]
        check(left == want, f"kézi váltás ({manual_key} = {manual_val}) után a(z) {manual_id} lépés kiesik az applied listából: {left}")
        check(snapshot_file()[1] == want, f"… és a pillanatkép-fájlból is ({snapshot_file()[1]})")
    elif manual_change or len(done_steps) >= 2:
        info("NINCS LEFEDVE ebben a futásban: nem volt olyan lépés, aminek a mezőjére megkülönböztethető kézi érték adható")
        want = [s["id"] for s in done_steps]
    col.label = "visszavonás"
    t_undo = time.time()
    rep = request({"type": "load_advisor_undo"})
    if want:
        check(isinstance(rep, dict) and rep.get("type") == "audio_opts", f"load_advisor_undo -> audio_opts ({rep and rep.get('type')})")
        expect = dict(opts_view(opts0))
        if manual_key:
            expect[manual_key] = manual_val
        got = opts_view(rep or {})
        check(got == expect, "visszavonás után minden mező az eredeti, a kézzel átírt marad"
                             f" (eltérés: { {k: (got[k], expect[k]) for k in expect if got[k] != expect[k]} or 'nincs'})")
        sn = wait_phase(col, ("snoozed",), 6.0) or adv(col)
        check(sn.get("phase") == "snoozed" and "applied" not in sn and "options" not in sn,
              f"visszavonás után snoozed, applied és options nélkül: {json.dumps(sn, ensure_ascii=False)}")
        check(snapshot_file()[1] == [], f"a pillanatkép-fájl kiürült ({snapshot_file()[1]})")
        want_rate = 384000 if expect["upsampleMaxRate"] == 384000 and expect["upsampleRule"] == 3 else None
        upn = wait_for(lambda: (lambda u: u if u.get("active") and (want_rate is None or u.get("targetRate") == want_rate)
                                else None)(col.last().get("upsample", {})), 15.0) or col.last().get("upsample", {})
        check(upn.get("active") is True and (want_rate is None or upn.get("targetRate") == want_rate),
              f"a szóló szám a visszaállított beállítással megy tovább ({upn.get('targetRate')} Hz, {time.time() - t_undo:.1f} s)")
        time.sleep(20.0)
        rows = advisor_rows(col, t_undo + 6.0)
        check(bool(rows) and all(r.get("phase") == "snoozed" and "options" not in r for r in rows),
              f"a visszavonás után 20 s-ig nincs új javaslat (snoozed marad; {len(rows)} üzenet, "
              f"legnagyobb badSec30: {max((r.get('badSec30', 0) for r in rows), default=0)})")
    else:
        check(is_error(rep, "not_offered"), "ha a kézi váltás után nem maradt könnyítés: not_offered")
        now_opts = opts_view(ul.set_opts() or {})
        check(now_opts.get(manual_key) == manual_val, f"… és a kézzel beírt érték marad ({manual_key} = {now_opts.get(manual_key)})")
    check(is_error(request({"type": "load_advisor_undo"}), "not_offered"), "második visszavonás: not_offered")

    ctl.send({"type": "player_stop"})
    time.sleep(0.5)
    ctl.s.close()
    final_protocol_checks(col, "beavatkozás")
    ul.set_opts(rateMode="system", upsampleRule=0, upsampleSystemAudio=False, upsampleEngine=0, upsamplePreset=1,
                upsamplePrecision=28, upsampleMaxRate=0, upsampleThreads=0)
    col.close()
    load_snapshot("a próba után")
    print(f"\n{('SIKERTELEN' if fails else 'MINDEN ELLENŐRZÉS SIKERES')} ({fails} hiba)")
    return 1 if fails else 0


def pause_player_path():
    """Az aq_pause_player a motorral azonos build-mappában van (a motor PID-jéből: /proc/<pid>/exe)."""
    try:
        exe = os.readlink(f"/proc/{PID}/exe")
    except OSError:
        return None
    p = os.path.join(os.path.dirname(exe), "aq_pause_player")
    return p if os.access(p, os.X_OK) else None


def engine_log():
    path = os.path.join(WORK, "engine.log")
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def stop_proc(p):
    if p is None:
        return
    p.terminate()
    try:
        p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p.kill()


def pause_test(pause_sec, engine):
    """6.2 / 5.: a forrás szünetel (a #118 szünetelő próbaforrásával): nincs javaslat és nincs védőháló."""
    load_snapshot("a próba előtt")
    col = Collector()
    col.start()
    if not verify_own_engine(col):
        print("A saját motor nem igazolható: a próba megáll (idegen motorra nem mérünk).")
        col.close()
        return 1
    print(f"[1] Élő út szünetelő forrással: 48 -> 96 kHz (motor {engine}), {pause_sec} s szünet", flush=True)
    player = pause_player_path()
    check(player is not None, f"aq_pause_player megtalálva ({player})")
    if player is None:
        col.close()
        return 1
    ul.set_opts(rateMode="follow", keepAwake=False, loadAdvisor=True, upsampleRule=1, upsampleMaxRate=0,
                upsampleEngine=engine, upsampleSystemAudio=True)
    time.sleep(1.0)
    p = subprocess.Popen([player, "48000"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        lu = wait_for(lambda: live_state(col) if live_state(col).get("active") and live_state(col).get("ownEngine") else None, 15.0) \
            or live_state(col)
        check(lu.get("active") is True and lu.get("ownEngine") is True, f"a híd a saját motorral megy: {lu}")
        col.label = "szünet előtt"
        time.sleep(12.0)
        before = adv(col)
        col.label = "szünet"
        t_pause = time.time()
        p.send_signal(signal.SIGUSR1)
        time.sleep(pause_sec)
        during = [m for t, _, _, m in col.status if t >= t_pause]
        p.send_signal(signal.SIGUSR2)
        col.label = "folytatás"
        t_res = time.time()
        back = wait_for(lambda: live_state(col) if live_state(col).get("active") and live_state(col).get("ownEngine") else None, 10.0) \
            or live_state(col)
        check(back.get("active") is True and back.get("ownEngine") is True,
              f"a folytatás után a felmintavételezés {time.time() - t_res:.1f} s alatt újra megy, nem maradt tiltva: {back}")
        time.sleep(15.0)
    finally:
        stop_proc(p)
    rows = [m for t, lab, _, m in col.status if lab in ("szünet előtt", "szünet", "folytatás")]
    las = [m.get("loadAdvisor") or {} for m in rows]
    lus = [m.get("liveUpsample") or {} for m in rows]
    phases = sorted({la.get("phase") for la in las})
    check(len(rows) >= 40, f"elég status üzenet ({len(rows)})")
    check(set(phases) <= {"ok", "watch"}, f"szünet előtt, alatt és után nincs javaslat (phase: {phases})")
    check(all("options" not in la and la.get("warn") is False for la in las), "nincs options, a warn végig hamis")
    check(all("safetyOff" not in x for x in lus), "a védőháló nem lépett közbe (nincs liveUpsample.safetyOff)")
    check(all(x.get("reason") != "rate_mismatch" for x in lus),
          f"nincs rate_mismatch ok (a szünet alatti okok: {sorted({str(x.get('reason')) for x in lus})})")
    bad_before = before.get("badSec30", 0)
    bad_max = max((la.get("badSec30", 0) for la in las), default=0)
    check(bad_max <= bad_before, f"a szünet és a folytatás nem ad rossz másodpercet (badSec30 előtte {bad_before}, legnagyobb {bad_max})")
    info(f"a szünet alatt {len(during)} status üzenet; a híd a szünet alatt aktív volt: "
         f"{sorted({bool((m.get('liveUpsample') or {}).get('active')) for m in during})}")
    log = engine_log()
    check("végső védőháló" not in log and "visszalépett közvetlen módba" not in log,
          "a motor naplójában nincs visszalépés (védőháló / közvetlen mód)")
    final_protocol_checks(col, "szünet")
    ul.set_opts(rateMode="system", upsampleRule=0, upsampleSystemAudio=False, upsampleEngine=0, upsampleMaxRate=0)
    col.close()
    load_snapshot("a próba után")
    print(f"\n{('SIKERTELEN' if fails else 'MINDEN ELLENŐRZÉS SIKERES')} ({fails} hiba)")
    return 1 if fails else 0


def thread_ticks(pid):
    """A motor szálainak eddigi CPU-ideje szálazonosító szerint (óraütés)."""
    out = {}
    try:
        for tid in os.listdir(f"/proc/{pid}/task"):
            try:
                data = open(f"/proc/{pid}/task/{tid}/stat").read()
                rest = data[data.rindex(")") + 2:].split()
                out[int(tid)] = int(rest[11]) + int(rest[12])
            except (OSError, ValueError):
                pass
    except OSError:
        pass
    return out


def safety_test(core, trip_wait):
    """6.2 / 6.: súlyos, tartós akadozás az élő úton -> liveUpsample.safetyOff -> live_upsample_retry -> újraindul.
    A súlyos akadozást a próba úgy hozza létre, hogy a híd feldolgozó szálát kiéhezteti: a szálat egy magra köti és a
    legalacsonyabb prioritásra teszi, majd ugyanarra a magra egy pörgő folyamatot indít. A bemenet közben tovább jön."""
    load_snapshot("a próba előtt")
    col = Collector()
    col.start()
    if not verify_own_engine(col):
        print("A saját motor nem igazolható: a próba megáll (idegen motorra nem mérünk).")
        col.close()
        return 1
    if core < 0:
        core = max(sorted(os.sched_getaffinity(0)))
    print("[1] Élő út: külső 48 kHz-es hangfolyam, saját motoros felmintavételezés (FFT-DD)", flush=True)
    wav = os.path.join(WORK, "overload_safety_48k.wav")
    make_wav(wav, 48000, 240)
    ul.set_opts(rateMode="follow", keepAwake=False, loadAdvisor=True, upsampleRule=3, upsampleMaxRate=192000,
                upsampleEngine=2, upsamplePreset=4, upsamplePassbandEnd=0.997, upsamplePrecision=32,
                upsampleSystemAudio=True)
    time.sleep(1.0)
    src = subprocess.Popen(["pw-play", "--target", "aqulify_sink", wav], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    spinner = None
    try:
        active = lambda: live_state(col) if live_state(col).get("active") and live_state(col).get("ownEngine") else None  # noqa: E731
        lu = wait_for(active, 15.0) or live_state(col)
        check(lu.get("active") is True and lu.get("ownEngine") is True and lu.get("targetRate", 0) > lu.get("srcRate", 1 << 30),
              f"a híd a saját motorral megy: {lu}")
        col.label = "alapállapot"
        t0 = thread_ticks(PID)
        time.sleep(8.0)
        t1 = thread_ticks(PID)
        base = [m.get("liveUpsample") or {} for _, lab, _, m in col.status if lab == "alapállapot"]
        check(bool(base) and all(x.get("active") and "safetyOff" not in x for x in base),
              f"terhelés nélkül 8 s-ig aktív, safetyOff nélkül ({len(base)} üzenet)")
        check(is_error(request({"type": "live_upsample_retry"}), "not_offered"), "live_upsample_retry tiltás nélkül: not_offered")

        print(f"[2] A híd feldolgozó szálának kiéheztetése a(z) {core}. magon (a bemenet tovább jön)", flush=True)
        hz = os.sysconf("SC_CLK_TCK")
        deltas = sorted(((t1.get(tid, 0) - t0.get(tid, 0)) / hz, tid) for tid in t1)
        busy_sec, tid = deltas[-1]
        try:
            tname = open(f"/proc/{PID}/task/{tid}/comm").read().strip()
        except OSError:
            tname = "?"
        info(f"a legtöbbet dolgozó szál: {tid} ({tname}), {busy_sec:.2f} s CPU-idő 8 s alatt; a következő: {deltas[-2][0]:.2f} s")
        check(busy_sec > 3 * max(deltas[-2][0], 0.01), "a feldolgozó szál egyértelműen azonosítható (CPU-idő szerint)")
        r1 = subprocess.run(["taskset", "-cp", str(core), str(tid)], capture_output=True, text=True)
        r2 = subprocess.run(["renice", "-n", "19", "-p", str(tid)], capture_output=True, text=True)
        check(r1.returncode == 0 and r2.returncode == 0, f"a szál a(z) {core}. magra kötve, 19-es nice értékkel ({r2.stdout.strip() or r2.stderr.strip()})")
        spinner = subprocess.Popen(["taskset", "-c", str(core), "sh", "-c", "while :; do :; done"],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        col.label = "éheztetés"
        t_starve = time.time()
        so = wait_for(lambda: live_state(col) if live_state(col).get("safetyOff") is True else None, trip_wait)
        took = time.time() - t_starve
        check(so is not None, f"a védőháló {took:.1f} s súlyos akadozás után kikapcsolta a saját motort: {so or live_state(col)}")
        if so is None:
            info(f"loadAdvisor: {adv(col)}")
            final_protocol_checks(col, "védőháló")
            col.close()
            print(f"\nSIKERTELEN ({fails} hiba)")
            return 1
        # Öt egymást követő súlyos (1 s-os) szelet kell; az első már fél szeletnyi kieséstől súlyos: legkorábban 4,5 s.
        check(took >= 4.5, f"a kikapcsolás nem jött 4,5 s-nál hamarabb ({took:.1f} s)")
        check(so.get("active") is False and so.get("ownEngine") is False and so.get("reason") == "rate_mismatch",
              "kikapcsolva: active és ownEngine hamis, a reason a régi klienseknek változatlanul rate_mismatch (M5)")
        info(f"loadAdvisor a kikapcsoláskor: {json.dumps(adv(col), ensure_ascii=False)}")
        col.label = "tiltva"
        time.sleep(6.0)
        held = [m.get("liveUpsample") or {} for _, lab, _, m in col.status if lab == "tiltva"]
        check(bool(held) and all(x.get("safetyOff") is True and not x.get("ownEngine") for x in held),
              f"a tiltás magától nem oldódik fel, amíg a forrás szól ({len(held)} üzenet)")
        check(src.poll() is None, "a forrás közben végig szól")

        print("[3] A terhelés megszűnik, live_upsample_retry: a felmintavételezés újraindul", flush=True)
        stop_proc(spinner)
        spinner = None
        time.sleep(1.0)
        col.label = "újrapróbálás"
        t_retry = time.time()
        rep = request({"type": "live_upsample_retry"})
        check(isinstance(rep, dict) and rep.get("type") == "audio_opts", f"live_upsample_retry -> audio_opts ({rep and rep.get('type')}, {(rep or {}).get('reason', '')})")
        again = wait_for(active, 20.0) or live_state(col)
        check(again.get("active") is True and again.get("ownEngine") is True and "safetyOff" not in again,
              f"a saját motor {time.time() - t_retry:.1f} s alatt újraindult, a safetyOff eltűnt: {again}")
        t_ok = time.time()
        time.sleep(15.0)
        after = [m.get("liveUpsample") or {} for t, _, _, m in col.status if t >= t_ok]
        check(bool(after) and all(x.get("active") and x.get("ownEngine") and "safetyOff" not in x for x in after),
              f"terhelés nélkül 15 s-ig aktív marad ({len(after)} üzenet)")
        check(is_error(request({"type": "live_upsample_retry"}), "not_offered"), "újabb live_upsample_retry tiltás nélkül: not_offered")
        # A napló fájlba megy, a motor pufferelve írja: a sorokra várni kell
        log_ok = wait_for(lambda: "végső védőháló" in engine_log() and "újrapróbálás a védőháló után" in engine_log(), 8.0)
        check(bool(log_ok), "a motor naplójában ott a védőháló visszalépése és az újrapróbálás")
    finally:
        stop_proc(spinner)
        stop_proc(src)
    final_protocol_checks(col, "védőháló")
    ul.set_opts(rateMode="system", upsampleRule=0, upsampleSystemAudio=False, upsampleEngine=0, upsamplePreset=1,
                upsamplePrecision=28, upsampleMaxRate=0)
    col.close()
    load_snapshot("a próba után")
    print(f"\n{('SIKERTELEN' if fails else 'MINDEN ELLENŐRZÉS SIKERES')} ({fails} hiba)")
    return 1 if fails else 0


def main():
    ap = argparse.ArgumentParser(description="Túlterhelés-érzékelés: élő próbák")
    ap.add_argument("--control", action="store_true", help="kontrollpróba: magas beállítás, terhelés nélkül nincs javaslat")
    ap.add_argument("--intervene", action="store_true",
                    help="beavatkozás: túlterhelés -> alkalmazás -> figyelés -> visszavonás (lassú motorbuild kell)")
    ap.add_argument("--pause", action="store_true", help="szünetelő forrás: nincs javaslat és nincs védőháló")
    ap.add_argument("--safety", action="store_true", help="végső védőháló: safetyOff, majd live_upsample_retry")
    ap.add_argument("--player-sec", type=int, default=120)
    ap.add_argument("--live-sec", type=int, default=60)
    ap.add_argument("--live-max-rate", type=int, default=192000)
    ap.add_argument("--live-engine", type=int, default=0, help="0: libsoxr, 1: FFT64, 2: FFT-DD")
    ap.add_argument("--overload-wait", type=int, default=120, help="beavatkozás: eddig vár a túlterhelésre (s)")
    ap.add_argument("--max-steps", type=int, default=6, help="beavatkozás: legfeljebb ennyi könnyítő lépés")
    ap.add_argument("--manual-change", action="store_true",
                    help="beavatkozás: a visszavonás előtt kézi váltás az egyik könnyített mezőn (egy lépésnél is)")
    ap.add_argument("--pause-sec", type=int, default=10)
    ap.add_argument("--core", type=int, default=-1, help="védőháló: a kiéheztetéshez használt mag (-1: az utolsó)")
    ap.add_argument("--trip-wait", type=int, default=45, help="védőháló: eddig vár a kikapcsolásra (s)")
    a = ap.parse_args()
    modes = [m for m in ("control", "intervene", "pause", "safety") if getattr(a, m)]
    if len(modes) != 1:
        print("Pontosan egy próbát adj meg: --control, --intervene, --pause vagy --safety.")
        return 2
    if a.intervene:
        return intervene(a.overload_wait, a.max_steps, a.manual_change)
    if a.pause:
        return pause_test(a.pause_sec, a.live_engine)
    if a.safety:
        return safety_test(a.core, a.trip_wait)
    return control(a.player_sec, a.live_sec, a.live_max_rate, a.live_engine)


if __name__ == "__main__":
    sys.exit(main())
