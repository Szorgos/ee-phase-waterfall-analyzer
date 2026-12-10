// Az import és a 4 csatornás (true stereo) IR teljes élő tesztje valódi felülettel (Playwright) és valódi
// PipeWire-motorral (J1, J2, J5, J6, J7, J11, J12).
// Indítás: tests/live/multiout_live.sh <build> node tests/live/gui_import_live.js
const { chromium } = require("playwright");
const { execFileSync } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");

const here = __dirname;
const repoRoot = path.resolve(here, "../..");
// Alapérték szándékosan nincs: a 47810-es port a telepített motoré. A port ellenőrzése minden kapcsolódás előtt fut.
if (!/^\d+$/.test(process.env.AQ_PORT || "")) { console.error("AQ_PORT nincs megadva; a telepített motor portjára (47810) a teszt nem kapcsolódik. Add meg a saját portodat (pl. AQ_PORT=47892), vagy indítsd a tesztet a multiout_live.sh kereten át."); process.exit(2); }
const port = Number(process.env.AQ_PORT);
const work = process.env.AQ_WORK || fs.mkdtempSync(path.join(os.tmpdir(), "aq_imp_live_"));
let fails = 0;

const check = (ok, msg) => {
  console.log((ok ? "  [OK]   " : "  [HIBA] ") + msg);
  if (!ok) fails++;
};

// A felület a beégetett ENGINE_PORTS listán keres motort (47810-től). Más porton futó, elszigetelt motorhoz
// (párhuzamos munkamenetek saját portja) a felület ideiglenes másolata készül a tároló gyökerében, csak ezzel a
// porttal; a relatív hivatkozások (gui_i18n.js stb.) így ugyanúgy működnek. A végén törlődik.
const guiOrig = path.resolve(repoRoot, "gui_integrated_system.html");
let guiFile = guiOrig;
if (port !== 47810) {
  const src = fs.readFileSync(guiOrig, "utf8");
  const re = /const ENGINE_PORTS = \[[^\]]*\];/;
  if (!re.test(src)) throw new Error("ENGINE_PORTS nem található a felületben");
  guiFile = path.resolve(repoRoot, `.gui_import_live_${process.pid}.html`);
  fs.writeFileSync(guiFile, src.replace(re, `const ENGINE_PORTS = [${port}];`));
  process.on("exit", () => { try { fs.unlinkSync(guiFile); } catch (e) { /* már törölve */ } });
}

const wait = ms => new Promise(r => setTimeout(r, ms));
const approx = (a, b, tol) => Math.abs(Number(a) - Number(b)) <= tol;

// Motor állapotának lekérdezése külön WebSocket-kapcsolaton (soha nem a felület állapotából)
function engineState(zone = 0) {
  const py = `
import json, os, sys
sys.path.insert(0, ${JSON.stringify(here)})
from wsclient import WS
ws = WS(${port})
ws.send({"type": "hello", "client": "import_live_state"})
ws.send({"type": "subscribe", "spectrum": 0})
st = ws.wait_type("state", limit=5000) or {}
if ${zone} > 0:
    ws.send({"type": "set_edit_zone", "zone": ${zone}})
    st = {}
    for _ in range(50):   # a korábbi állapotüzenetek átugrása: a kért zóna válaszát várjuk
        m = ws.wait_type("state", limit=5000)
        if m is None or m.get("zone") == ${zone}:
            st = m or {}
            break
print(json.dumps(st))
`;
  const out = execFileSync("python3", ["-I", "-c", py], { encoding: "utf8" }).trim();
  return JSON.parse(out.split("\n").pop());
}

// 4 csatornás vagy N csatornás float32 WAV előállítása (tesztadatokhoz)
function writeFloatWav(filePath, channels, sr = 48000) {
  const numCh = channels.length;
  const frames = channels[0].length;
  const dataBytes = frames * numCh * 4;
  const buf = Buffer.alloc(44 + dataBytes);
  buf.write("RIFF", 0);
  buf.writeUInt32LE(36 + dataBytes, 4);
  buf.write("WAVE", 8);
  buf.write("fmt ", 12);
  buf.writeUInt32LE(16, 16);
  buf.writeUInt16LE(3, 20); // IEEE float
  buf.writeUInt16LE(numCh, 22);
  buf.writeUInt32LE(sr, 24);
  buf.writeUInt32LE(sr * numCh * 4, 28);
  buf.writeUInt16LE(numCh * 4, 32);
  buf.writeUInt16LE(32, 34);
  buf.write("data", 36);
  buf.writeUInt32LE(dataBytes, 40);
  let off = 44;
  for (let i = 0; i < frames; i++) {
    for (let c = 0; c < numCh; c++) {
      buf.writeFloatLE(channels[c][i], off);
      off += 4;
    }
  }
  fs.mkdirSync(path.dirname(filePath), { recursive: true });
  fs.writeFileSync(filePath, buf);
}

// Valódi PipeWire lejátszás és felvétel true-stereo impulzus-méréshez (J11, J6)
function measureTrueStereoLive(tag, targets) {
  const py = `
import json, os, struct, subprocess, sys, time, wave
import numpy as np

work = ${JSON.stringify(work)}
tag = ${JSON.stringify(tag)}
targets = ${JSON.stringify(targets)}
sr = 48000
n = sr * 3
L = np.zeros(n, dtype=np.float64)
R = np.zeros(n, dtype=np.float64)
# Bal impulzus 0.6 s-nal, jobb impulzus 1.6 s-nal (tiszta, egymastol tavoli valaszablak)
L[int(0.6 * sr)] = 0.85
R[int(1.6 * sr)] = 0.85

src = os.path.join(work, f"ts_src_{tag}.wav")
w = wave.open(src, "wb")
w.setnchannels(2); w.setsampwidth(2); w.setframerate(sr)
inter = np.empty(2 * n, dtype=np.int16)
inter[0::2] = np.clip(L * 32767, -32768, 32767).astype(np.int16)
inter[1::2] = np.clip(R * 32767, -32768, 32767).astype(np.int16)
w.writeframes(inter.tobytes()); w.close()

recs = []
files = {}
for t in targets:
    out = os.path.join(work, f"ts_rec_{tag}_{t}.wav")
    files[t] = out
    recs.append(subprocess.Popen([
        "pw-record", "--target", t, "-P", "{ stream.capture.sink = true }",
        "--rate", str(sr), "--channels", "2", "--format", "s16", out
    ]))
time.sleep(0.8)
subprocess.run(["pw-play", "--target", "aqulify_sink", src], check=True)
time.sleep(0.4)
for r in recs:
    r.terminate()
    r.wait()

def analyze_wav(p):
    w = wave.open(p, "rb")
    d = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).reshape(-1, 2).astype(np.float64) / 32768.0
    w.close()
    res = {"samples": int(len(d))}
    # Elso ablak: bal impulzus (L > 0.4)
    idxL = np.where(np.abs(d[:, 0]) > 0.4)[0]
    if len(idxL) == 0:
        res["err"] = "nincs_bal_impulzus"
        return res
    tL = int(idxL[0])
    # A bal impulzus ablakaban a legnagyobb L es R csucs ([tL-2 .. tL+60])
    wL1 = d[max(0, tL - 2): tL + 60, 0]
    wR1 = d[max(0, tL - 2): tL + 60, 1]
    base1 = max(0, tL - 2)
    pLL = base1 + int(np.argmax(np.abs(wL1)))
    pLR = base1 + int(np.argmax(np.abs(wR1)))
    res["ll_amp"] = float(d[pLL, 0])
    res["lr_lag"] = int(pLR - pLL)
    res["lr_amp"] = float(d[pLR, 1])
    res["lr_max_abs"] = float(np.max(np.abs(wR1)))
    res["lr_at_13"] = float(d[pLL + 13, 1]) if pLL + 13 < len(d) else 0.0

    # Masodik ablak: jobb impulzus (tL + 24000 utan, R > 0.35)
    start2 = pLL + 24000
    d2 = d[start2:]
    idxR = np.where(np.abs(d2[:, 1]) > 0.35)[0]
    if len(idxR) == 0:
        res["err"] = "nincs_jobb_impulzus"
        return res
    pRR = start2 + int(idxR[0])
    a2 = max(start2, pRR - 40)
    b2 = min(len(d), pRR + 40)
    wL2 = d[a2:b2, 0]
    wR2 = d[a2:b2, 1]
    pRR_exact = a2 + int(np.argmax(np.abs(wR2)))
    pRL = a2 + int(np.argmax(np.abs(wL2)))
    res["rr_amp"] = float(d[pRR_exact, 1])
    res["rl_lead_before_rr"] = int(pRR_exact - pRL)  # elvart: 29 - 13 = 16
    res["rl_amp"] = float(d[pRL, 0])
    res["rl_max_abs"] = float(np.max(np.abs(wL2)))
    tR_est = pRR_exact - 29
    res["rl_at_7"] = float(d[tR_est + 7, 0]) if 0 <= tR_est + 7 < len(d) else 0.0
    return res

out = {t: analyze_wav(files[t]) for t in targets}
print(json.dumps(out))
`;
  const raw = execFileSync("python3", ["-I", "-c", py], { encoding: "utf8" }).trim();
  return JSON.parse(raw.split("\n").pop());
}

// Közvetlen bináris AEIR csomag küldése a motor hídjának (J5 teszthez)
function sendRawAeir(ch, frames, sr = 48000, name = "raw.wav") {
  const py = `
import json, os, struct, sys, time
sys.path.insert(0, ${JSON.stringify(here)})
from wsclient import WS
ws = WS(${port})
ws.send({"type": "hello", "client": "raw_aeir_test"})
ws.send({"type": "subscribe", "spectrum": 0})
ws.wait_type("state", limit=5000)
nm = ${JSON.stringify(name)}.encode("utf-8")
hdr = b"AEIR" + struct.pack("<IIIII", 1, ${sr}, ${ch}, ${frames}, len(nm)) + nm
samples = [0.0] * (${frames} * ${ch})
if len(samples) > 0:
    samples[0] = 1.0
payload = hdr + struct.pack("<" + "f" * len(samples), *samples)
ws.send_binary(payload)
time.sleep(0.5)
ws.s.close()
`;
  execFileSync("python3", ["-I", "-c", py], { encoding: "utf8" });
}

(async () => {
  // J12: a 11 mintafájl előállítása a tárolóbeli generate.py-jal friss munkamappába
  const sampleDir = path.join(work, "import_mintak");
  fs.mkdirSync(sampleDir, { recursive: true });
  fs.copyFileSync(path.join(repoRoot, "tests/data/import/generate.py"), path.join(sampleDir, "generate.py"));
  execFileSync("python3", ["-I", path.join(sampleDir, "generate.py")], { encoding: "utf8" });
  check(fs.existsSync(path.join(sampleDir, "01-parametrikus.txt")) &&
        fs.existsSync(path.join(sampleDir, "08-ir/true-stereo-4ch.wav")) &&
        fs.existsSync(path.join(sampleDir, "11-camilladsp.yml")),
        "J12: a 11 mintafájl frissen előállt a tests/data/import/generate.py segítségével");

  // Extra aszimmetrikus true-stereo WAV (J11, J6) és 5 csatornás WAV (J5)
  const N = 256;
  const dirac = (at, amp = 1.0) => { const a = new Float32Array(N); a[at] = amp; return a; };
  const asymPath = path.join(sampleDir, "08-ir/j11-true-stereo-asym.wav");
  writeFloatWav(asymPath, [dirac(0, 1.0), dirac(7, 0.6), dirac(13, 0.4), dirac(29, 0.8)], 48000);
  const fiveChPath = path.join(sampleDir, "08-ir/ot-csatorna.wav");
  writeFloatWav(fiveChPath, [dirac(0), dirac(0), dirac(0), dirac(0), dirac(0)], 48000);

  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 1600, height: 1000 } });
  const jsErrors = [];
  const alerts = [];
  page.on("pageerror", e => jsErrors.push(e.message));
  page.on("dialog", async d => { alerts.push(d.message()); await d.accept(); });
  // A teszt nem függhet a GitHubtól: az automatikus frissítés-keresés ablaka elfogná a kattintásokat (lásd gui_port.js)
  await page.addInitScript(() => { try { localStorage.setItem("aqulify_upd_auto", "0"); } catch (e) {} });

  await page.goto("file://" + guiFile + "?ui=4"); // a régi (4.x) felület; alapból az 5.0 indulna
  await page.waitForFunction(() => typeof isPipewireConnected !== "undefined" && isPipewireConnected && guiStateSynced, null, { timeout: 15000 });
  await wait(800);

  // Segédfüggvény: EQ / szöveges fájl(ok) importálása a valódi felületi modalon át
  async function importViaModal(filePaths, apply = true) {
    alerts.length = 0;
    await page.click("#btnImportAutoEq");
    await wait(150);
    await page.click("#tabBtnManual");
    await wait(150);
    await page.setInputFiles("#fileEqUpload", filePaths);
    await wait(450);
    const detected = await page.evaluate(() => (document.getElementById("detectedFormatName")?.textContent || "").trim());
    if (apply) {
      await page.click('#modalTabManual button[onclick="processAutoEqImport()"]');
      await wait(700);
    }
    const toast = await page.evaluate(() => (document.getElementById("aetherToast")?.textContent || "").trim());
    // Modal bezárása, ha még nyitva maradt (pl. elutasított fájl esetén)
    await page.evaluate(() => { if (typeof closeImportModal === "function") closeImportModal(); });
    await wait(150);
    return { detected, toast, alerts: [...alerts] };
  }

  // --- 01: 01-parametrikus.txt ---
  console.log("[01] 01-parametrikus.txt");
  {
    const ui = await importViaModal([path.join(sampleDir, "01-parametrikus.txt")]);
    const st = engineState();
    const b = st.bands || [];
    const exp = [[65, 5.8, 1.41], [120, -8.5, 4.2], [105, 3.0, 0.7], [10000, -2.0, 0.71]];
    const okBands = b.length === 4 &&
      exp.every(([f, g, q], i) => approx(b[i].freq, f, 0.5) && approx(b[i].gain, g, 0.1) && approx(b[i].q, q, 0.05));
    // A fájl -6,2 dB-t ír elő, de az EQ-görbe csúcsa ennél nagyobb: a túlvezérlés elleni védelem -8,5 dB-t állít be, és
    // a visszajelzés ezt mondja (tulajdonosi döntés, 2026-12-09: a védelem marad, igaz felirat)
    check(okBands && st.eqSplit === 0 && approx(st.preamp, -8.5, 0.05),
          `01: motor eqSplit=${st.eqSplit}, ${b.length} sáv (várt: 4), preamp=${st.preamp} (várt: -8.5)`);
    const txt = await page.evaluate(() => ({ guard: t("imp.noteGuardFile", { file: "-6.2" }), file: t("imp.noteFromFile") }));
    check(/-8\.5 dB/.test(ui.toast) && ui.toast.includes(txt.guard) && !ui.toast.includes(txt.file),
          `01: a visszajelzés a beállított -8,5 dB-t és a védelmet nevezi meg (toast="${ui.toast.replace(/\s+/g, " ").slice(0, 220)}")`);
    check(/OFF/.test(ui.toast) && ui.alerts.length === 0,
          `01: a kihagyott OFF sor a visszajelzésben megnevezve (toast="${ui.toast.replace(/\s+/g, " ").slice(0, 200)}")`);
  }

  // --- 02: 02-szoba-bal-jobb.txt (J2, M3, M4, M5) ---
  console.log("[02] 02-szoba-bal-jobb.txt");
  {
    const ui = await importViaModal([path.join(sampleDir, "02-szoba-bal-jobb.txt")]);
    const st = engineState();
    // Ellenpróba a 01-hez: ha a védelem nem módosít, a felirat a fájlból beolvasott értéket mondja
    const fromFile = await page.evaluate(() => t("imp.noteFromFile"));
    check(/-5\.0 dB/.test(ui.toast) && ui.toast.includes(fromFile),
          `02: a visszajelzés a fájlból beolvasott -5,0 dB-t mondja`);
    const bL = st.bands || [];
    const bR = st.bandsR || [];
    const expL = [[42, -7.5, 6.0], [87, -4.0, 3.5], [210, 2.5, 2.0], [8000, -1.5, 0.71]];
    const expR = [[45, -6.0, 5.5], [160, -3.5, 4.0], [8000, -1.5, 0.71]];
    const okL = bL.length === 4 && expL.every(([f, g, q], i) => approx(bL[i].freq, f, 0.5) && approx(bL[i].gain, g, 0.1) && approx(bL[i].q, q, 0.05));
    const okR = bR.length === 3 && expR.every(([f, g, q], i) => approx(bR[i].freq, f, 0.5) && approx(bR[i].gain, g, 0.1) && approx(bR[i].q, q, 0.05));
    const okDelay = st.outstage && approx(st.outstage.delayL, 0.35, 0.02) && approx(st.outstage.delayR, 0.0, 0.02) && st.modules.outstage === 1;
    check(st.eqSplit === 1 && okL && okR && approx(st.preamp, -5.0, 0.05) && okDelay,
          `02 (J2): motor eqSplit=${st.eqSplit}, L=${bL.length}, R=${bR.length}, preamp=${st.preamp}, delayL=${st.outstage?.delayL}, delayR=${st.outstage?.delayR}`);
  }

  // --- 03: 03-azonos-bal-jobb.txt ---
  console.log("[03] 03-azonos-bal-jobb.txt");
  {
    // Az „LS 6dB” elsőfokú polc: a motor csak másodfokút tud, ezért a sor megnevezve kimarad (tulajdonosi döntés,
    // 2026-12-09: pontosan vagy kimondva kimarad; VART-EREDMENYEK.md). A motorba csak a PK 60 Hz kerül.
    const ui = await importViaModal([path.join(sampleDir, "03-azonos-bal-jobb.txt")]);
    const st = engineState();
    const b = st.bands || [];
    const ok = st.eqSplit === 0 && b.length === 1 &&
      approx(b[0].freq, 60, 0.5) && approx(b[0].gain, -6.0, 0.1) && approx(b[0].q, 4.0, 0.05);
    check(ok, `03: motor eqSplit=${st.eqSplit}, ${b.length} sáv (várt: 1, PK 60 Hz -6 dB Q 4)`);
    // A felület meg is nevezi a kihagyott sort (a sor szövege nyelvfüggetlen)
    check(/LS 6dB/.test(ui.toast) && ui.alerts.length === 0,
          `03: a kihagyott „LS 6dB” sor a visszajelzésben megnevezve (toast="${ui.toast.replace(/\s+/g, " ").slice(0, 160)}")`);
  }

  // --- 04: 04-meredekseg.txt ---
  console.log("[04] 04-meredekseg.txt");
  {
    const ui = await importViaModal([path.join(sampleDir, "04-meredekseg.txt")]);
    const st = engineState();
    const b = st.bands || [];
    // Típusok: 2 = felül-, 4 = aluláteresztő, 5 = mélypolc; mód: 6 = APO, 2 = BWC (a 24 dB/okt meredekség csak ott hat)
    const exp = [
      { type: 2, mode: 6, slope: 0, freq: 25 },
      { type: 4, mode: 6, slope: 0, freq: 18000, q: 0.71 },
      { type: 5, freq: 80, gain: 3.0 },
      { type: 2, mode: 2, slope: 1, freq: 30 },
    ];
    const ok = b.length === exp.length && exp.every((e, i) =>
      Object.entries(e).every(([k, v]) => approx(b[i][k], v, k === "freq" ? 0.5 : 0.05)));
    check(ok, `04: motorban ${b.length} sáv (várt: 4), HP 30 Hz mód/slope=${b[3]?.mode}/${b[3]?.slope} (várt 2/1)`);
    check(/HS 6dB/.test(ui.toast) && ui.alerts.length === 0,
          `04: a kihagyott „HS 6dB” sor a visszajelzésben megnevezve (toast="${ui.toast.replace(/\s+/g, " ").slice(0, 200)}")`);
  }

  // --- 05: 05-grafikus.txt ---
  console.log("[05] 05-grafikus.txt");
  {
    const ui = await importViaModal([path.join(sampleDir, "05-grafikus.txt")]);
    const st = engineState();
    const errShown = /dB/i.test(ui.detected) || /dB/i.test(ui.toast);
    check(st.modules.eq === 1 && st.bands && st.bands.length >= 1 && st.bands.length <= 10 && errShown,
          `05: GraphicEQ illesztve (${st.bands?.length} sáv, eltérés dB-ben kijelezve: ${errShown})`);
  }

  // --- 06: 06-include (fo.txt, kilepo.txt, kor-a.txt) ---
  console.log("[06] 06-include (fo.txt, kilepo.txt, kor-a.txt)");
  {
    // NINCS MEGVALÓSÍTVA: Include követése a felületen (a böngésző nem olvashatja a hivatkozott fájlt; tulajdonosi döntés,
    // 2026-12-09: most nem). A teszt a mai, megnevezett viselkedést ellenőrzi; a követést a tests/test_import.js fedi le.
    // fo.txt: csak Include-okat ad hozzá a preamphoz, ezért nincs betölthető szűrő: megnevezett figyelmeztetés, a motor
    // állapota változatlan.
    const beforeFo = engineState();
    const uiFo = await importViaModal([path.join(sampleDir, "06-include/fo.txt")]);
    const stFo = engineState();
    const namedFo = uiFo.alerts.length === 1 && /Include/.test(uiFo.alerts[0]) &&
      /basszus\.txt/.test(uiFo.alerts[0]) && /magas\.txt/.test(uiFo.alerts[0]);
    const keptFo = JSON.stringify(stFo.bands) === JSON.stringify(beforeFo.bands) && stFo.preamp === beforeFo.preamp;
    check(namedFo && keptFo, `06/fo.txt: az Include-ok megnevezve (${namedFo}), motor változatlan (${keptFo})`);

    // kilepo.txt: mindhárom Include elutasítva, a motor előző állapota változatlan
    const before = engineState();
    const uiKil = await importViaModal([path.join(sampleDir, "06-include/kilepo.txt")]);
    const stKil = engineState();
    const rejected = uiKil.alerts.length > 0 && /kilép|tiltott|forbidden|escape/i.test(uiKil.alerts.join(" ") + " " + uiKil.detected);
    const unchanged = JSON.stringify(stKil.bands) === JSON.stringify(before.bands) && stKil.preamp === before.preamp;
    check(rejected && unchanged, `06/kilepo.txt: elutasítva (${rejected}), motor változatlan (${unchanged})`);

    // kor-a.txt: PK 100 betöltődik, az Include (kor-b.txt) megnevezve kimarad (a körkörösség felismerése: test_import.js)
    const uiKor = await importViaModal([path.join(sampleDir, "06-include/kor-a.txt")]);
    const stKor = engineState();
    const namedKor = /Include/.test(uiKor.toast) && /kor-b\.txt/.test(uiKor.toast);
    const okKor = stKor.bands && stKor.bands.length === 1 && approx(stKor.bands[0].freq, 100, 0.5) && namedKor;
    check(okKor && uiKor.alerts.length === 0, `06/kor-a.txt: PK 100 betöltve, az Include megnevezve (${namedKor})`);
  }

  // --- 07: 07-konvolucio (eq.txt + WAV-ok, hianyzo.txt) ---
  console.log("[07] 07-konvolucio (eq.txt, hianyzo.txt)");
  {
    await importViaModal([
      path.join(sampleDir, "07-konvolucio/eq.txt"),
      path.join(sampleDir, "07-konvolucio/ir-bal.wav"),
      path.join(sampleDir, "07-konvolucio/ir-jobb.wav")
    ]);
    await wait(600);
    const st7 = engineState();
    check(approx(st7.preamp, -2.0, 0.05) && st7.modules.convolver === 1 && st7.ir && st7.ir.channels === 2 && st7.ir.frames === 256,
          `07/eq.txt: preamp=${st7.preamp}, convolver=${st7.modules.convolver}, IR=${st7.ir?.name} (${st7.ir?.channels}ch, ${st7.ir?.frames}f)`);

    // hianyzo.txt: nem található, semmi más nem változik a motorban
    const uiMiss = await importViaModal([path.join(sampleDir, "07-konvolucio/hianyzo.txt")]);
    const stMiss = engineState();
    const missMsg = /nincs-ilyen\.wav/i.test(uiMiss.alerts.join(" ") + " " + uiMiss.detected);
    const kept = approx(stMiss.preamp, -2.0, 0.05) && stMiss.modules.convolver === 1 && stMiss.ir && stMiss.ir.frames === 256;
    check(missMsg && kept, `07/hianyzo.txt: hibaüzenet (${missMsg}), korábbi motorállapot érintetlen (${kept})`);
  }

  // --- 09: 09-copy.txt, 09-copy-bonyolult.txt, 09-egyeb-sorok.txt ---
  console.log("[09] 09-copy, 09-copy-bonyolult, 09-egyeb-sorok");
  {
    // NINCS MEGVALÓSÍTVA: csatornacsere az importban (tulajdonosi döntés, 2026-12-09: a sor megnevezve marad ki)
    const uiC = await importViaModal([path.join(sampleDir, "09-copy.txt")]);
    const stC = engineState();
    const swapTxt = await page.evaluate(() => t("skip.copySwap"));
    const namedSwap = /Copy: L=R R=L/.test(uiC.toast) && uiC.toast.includes(swapTxt);
    const noSwap = !(stC.modules.stereo === 1 && stC.stereo && stC.stereo.mode === 6) && stC.eqSplit === 0;
    const okBand = stC.bands && stC.bands.length === 1 && approx(stC.bands[0].freq, 100, 0.5) && approx(stC.bands[0].gain, -2.0, 0.1);
    check(namedSwap && noSwap && okBand, `09/copy: a csere sora megnevezve kimarad (${namedSwap}), nincs csere (${noSwap}), PK 100 betöltve`);

    const uiBony = await importViaModal([path.join(sampleDir, "09-copy-bonyolult.txt")]);
    const stBony = engineState();
    const skipBony = /Copy:/.test(uiBony.toast);
    check(skipBony && stBony.bands && stBony.bands.length === 1 && approx(stBony.bands[0].freq, 100, 0.5),
          `09/copy-bonyolult: a Copy sor megnevezve kimarad (${skipBony}), PK 100 betöltve`);

    const uiEgy = await importViaModal([path.join(sampleDir, "09-egyeb-sorok.txt")]);
    const stEgy = engineState();
    const skipEgy = /Device|Stage|Eval|XYZ/.test(uiEgy.toast);
    check(skipEgy && stEgy.bands && stEgy.bands.length === 1 && approx(stEgy.bands[0].freq, 1000, 0.5),
          `09/egyeb-sorok: PK 1000 betöltve, a többi sor megnevezve kimarad (toast="${uiEgy.toast.replace(/\s+/g, " ").slice(0, 240)}")`);
  }

  // --- 10: 10-mikrofon-kalibracio.txt (+ 10-meres.csv, 10-celgorbe.txt) ---
  console.log("[10] 10-mikrofon-kalibracio.txt, 10-meres.csv, 10-celgorbe.txt");
  {
    await page.evaluate(() => openRoomWizard());
    await wait(200);
    await page.setInputFiles("#rwCalFileInput", path.join(sampleDir, "10-mikrofon-kalibracio.txt"));
    await wait(400);
    const calTxt = await page.evaluate(() => (document.getElementById("rwCalFileStatus")?.textContent || "").trim());
    const calOk = await page.evaluate(() => !!(rwActiveMicCal && rwActiveMicCal.parsed && rwActiveMicCal.parsed.ok && rwActiveMicCal.parsed.points.length === 30));
    check(calOk && /30/.test(calTxt), `10/mikrofon-kalibracio: 30 pont betöltve a szobakorrekció varázslóba (${calTxt})`);
    await page.evaluate(() => closeRoomWizard());
    await wait(150);

    // 10-meres.csv és 10-celgorbe.txt feldolgozása a böngésző AqulifyImport moduljával
    const csvRes = await page.evaluate(({ mText, cText }) => {
      const mPts = AqulifyImport.parseCsvPoints(mText);
      const cPts = AqulifyImport.parseCsvPoints(cText);
      let peak = mPts[0] || [0, 0];
      for (const p of mPts) if (p[1] > peak[1]) peak = p;
      return { mCount: mPts.length, peakF: peak[0], peakDb: peak[1], cCount: cPts.length, cFirst: cPts[0], cLast: cPts[cPts.length - 1] };
    }, {
      mText: fs.readFileSync(path.join(sampleDir, "10-meres.csv"), "utf8"),
      cText: fs.readFileSync(path.join(sampleDir, "10-celgorbe.txt"), "utf8")
    });
    check(csvRes.mCount > 100 && approx(csvRes.peakF, 45, 5) && approx(csvRes.peakDb - 75, 6, 0.5) &&
          csvRes.cCount === 6 && approx(csvRes.cFirst[1], 4.0, 0.1) && approx(csvRes.cLast[1], -4.0, 0.1),
          `10/meres+celgorbe: mérés ${csvRes.mCount} pont (csúcs ${csvRes.peakF.toFixed(1)} Hz / ${csvRes.peakDb.toFixed(1)} dB), célgörbe ${csvRes.cCount} pont`);
  }

  // --- 11: 11-camilladsp.yml ---
  console.log("[11] 11-camilladsp.yml");
  {
    const ui = await importViaModal([path.join(sampleDir, "11-camilladsp.yml")]);
    const st = engineState();
    const bL = st.bands || [];
    const bR = st.bandsR || [];
    const side = (b, peak) => b.length === 3 && approx(b[0].freq, 25, 0.5) && b[0].type === 2 &&
      approx(b[1].freq, peak[0], 0.5) && approx(b[1].gain, peak[1], 0.1) && approx(b[1].q, 5.0, 0.05) &&
      approx(b[2].freq, 8000, 1.0) && approx(b[2].gain, -1.5, 0.1) && b[2].type === 3;
    check(st.eqSplit === 1 && side(bL, [44, -7.0]) && side(bR, [47, -6.0]) && approx(st.preamp, -5.0, 0.05) &&
          approx(st.outstage?.delayL, 0.35, 0.02) && approx(st.outstage?.delayR, 0.0, 0.02) && st.modules.convolver === 0,
          `11/camilladsp: eqSplit=${st.eqSplit}, L=${bL.length}, R=${bR.length}, preamp=${st.preamp}, delayL=${st.outstage?.delayL}, convolver=${st.modules.convolver}`);
    check(/DiffEq|iir_custom/i.test(ui.toast) && ui.alerts.length === 0,
          `11: a kihagyott DiffEq szűrő a visszajelzésben megnevezve (toast="${ui.toast.replace(/\s+/g, " ").slice(0, 200)}")`);
  }

  // --- 08: 08-ir WAV változatok + 4 csatornás true-stereo + 3/5 csatorna elutasítás + sérült ---
  console.log("[08] 08-ir WAV-ok, true-stereo UI, 3/5 csatorna elutasítás, sérült WAV");
  await page.click("#tabBtn-convolver");
  await wait(300);

  async function loadConvFiles(paths) {
    alerts.length = 0;
    await page.setInputFiles("#convFileInput", paths);
    await wait(650);
    const info = await page.evaluate(() => (document.getElementById("convIrInfo")?.textContent || "").trim());
    return { info, alerts: [...alerts] };
  }

  for (const [fn, expSr] of [
    ["sztereo-float.wav", 48000],
    ["sztereo-pcm16.wav", 48000],
    ["sztereo-pcm24.wav", 48000],
    ["sztereo-extensible.wav", 48000],
    ["sztereo-44k1.wav", 44100]
  ]) {
    await loadConvFiles([path.join(sampleDir, "08-ir", fn)]);
    const st = engineState();
    check(st.ir && st.ir.name === fn && st.ir.channels === 2 && st.ir.frames === 256 && st.ir.sr === expSr,
          `08/${fn}: motorban ${st.ir?.channels}ch, ${st.ir?.frames}f, ${st.ir?.sr} Hz`);
  }

  // 4 csatornás true-stereo-4ch.wav a felületen át (felirat + motor)
  {
    const uiTs = await loadConvFiles([path.join(sampleDir, "08-ir/true-stereo-4ch.wav")]);
    const st = engineState();
    const uiHasTs = /true\s*stereo/i.test(uiTs.info) && /LL.*LR.*RL.*RR/.test(uiTs.info);
    check(st.ir && st.ir.name === "true-stereo-4ch.wav" && st.ir.channels === 4 && st.ir.frames === 256 && uiHasTs &&
          uiTs.alerts.length === 0,
          `08/true-stereo-4ch: motor 4ch (${st.ir?.channels}ch), UI="${uiTs.info}", alert=${uiTs.alerts.length}`);
  }

  // J5: 3 csatornás, 5 csatornás és sérült WAV elutasítása (korábbi true-stereo IR érintetlen marad!)
  for (const [fn, label] of [
    ["harom-csatorna.wav", "3 csatornás"],
    ["ot-csatorna.wav", "5 csatornás"],
    ["serult.wav", "sérült WAV"]
  ]) {
    const uiBad = await loadConvFiles([path.join(sampleDir, "08-ir", fn)]);
    const st = engineState();
    const kept = st.ir && st.ir.name === "true-stereo-4ch.wav" && st.ir.channels === 4;
    // A 3 és 5 csatornás fájlnál az üzenet a tényleges csatornaszámot mondja
    const nCh = fn === "harom-csatorna.wav" ? 3 : (fn === "ot-csatorna.wav" ? 5 : 0);
    const reasonOk = nCh === 0 || uiBad.alerts.some(a => a.includes(String(nCh)) && /csatorn|channel/i.test(a));
    check(uiBad.alerts.length > 0 && kept && reasonOk,
          `08/${fn} (${label}, J5): elutasítva alerttel (${uiBad.alerts.length}), motorban az előző IR változatlan (${st.ir?.name}, ${st.ir?.channels}ch)`);
  }

  // J5 közvetlen protokoll: 5 csatornás bináris AEIR közvetlenül a motorra → elutasítva, korábbi IR változatlan
  {
    sendRawAeir(5, 64, 48000, "direct5ch.wav");
    const st = engineState();
    check(st.ir && st.ir.name === "true-stereo-4ch.wav" && st.ir.channels === 4,
          `J5 közvetlen 5ch AEIR elutasítva a motorban (maradt: ${st.ir?.name}, ${st.ir?.channels}ch)`);
  }

  // --- J11: élő hangmérés a hídon át 4 csatornás aszimmetrikus true-stereo IR-rel (LL@0=1.0, LR@7=0.6, RL@13=0.4, RR@29=0.8) ---
  console.log("[J11] Élő PipeWire hangmérés: 4 csatornás true-stereo IR a fő kimeneten");
  {
    // Minden más modul ki, autogain ki, dry -100, wet 0, preamp 0
    await page.evaluate(() => {
      for (const m of ["eq", "crossfeed", "limiter", "bass", "mono", "autogain", "magic", "loudness", "stereo", "outstage"]) {
        if (typeof setModuleActive === "function") setModuleActive(m, false);
      }
      setCtl("convAutogain", false);
      setCtl("convDry", -100);
      setCtl("convWet", 0);
      setCtl("convIrWidth", 100);
      setCtl("convInGain", 0);
      setCtl("convOutGain", 0);
      sendConvolver();
      currentPreamp = 0;
      sendParamToPipewire("set_preamp", 0);
    });
    await wait(400);
    await loadConvFiles([asymPath]);
    await wait(800);
    const st = engineState();
    check(st.ir && st.ir.channels === 4 && st.modules.convolver === 1 && st.convolver && st.convolver.autogain === 0,
          `J11 előkészítés: motor 4ch IR aktív, autogain=${st.convolver?.autogain}`);
    const m = measureTrueStereoLive("main_j11", ["dac_a"]).dac_a;
    const okMain = !m.err &&
      approx(m.ll_amp, 0.85, 0.08) &&
      m.lr_lag === 7 && approx(m.lr_amp, 0.51, 0.06) && Math.abs(m.lr_at_13) < 0.04 &&
      m.rl_lead_before_rr === 16 && approx(m.rl_amp, 0.34, 0.06) && Math.abs(m.rl_at_7) < 0.04 &&
      approx(m.rr_amp, 0.68, 0.08);
    check(okMain,
          `J11 fő kimenet (dac_a): LL=${m.ll_amp?.toFixed(3)}, LR lag=${m.lr_lag} (7) amp=${m.lr_amp?.toFixed(3)} (@13=${m.lr_at_13?.toFixed(3)}), ` +
          `RL lead=${m.rl_lead_before_rr} (16) amp=${m.rl_amp?.toFixed(3)} (@7=${m.rl_at_7?.toFixed(3)}), RR=${m.rr_amp?.toFixed(3)}`);
  }

  // --- J6: kimenetenkénti (2. zóna, dac_b) true-stereo IR élő hangméréssel (M7 gyilkos) ---
  console.log("[J6] Élő PipeWire hangmérés: 4 csatornás true-stereo IR a 2. zónán (dac_b), 1. kimenet tiszta");
  {
    // 1. kimenet konvolver kikapcsolása
    await page.click("#btnToggle-convolver");
    await wait(500);
    // Több kimenet (zónák) bekapcsolása, 2. kimenet = dac_b
    await page.click("#tabBtn-outputs");
    await wait(300);
    await page.click("#btnMoToggle");
    await page.waitForFunction(() => moStatus && moStatus.enabled === true, null, { timeout: 15000 });
    await page.waitForSelector('#moTable tr[data-k="1"] .mo-sink option[value="dac_b"]', { state: "attached", timeout: 15000 });
    await page.selectOption('#moTable tr[data-k="1"] .mo-sink', "dac_b");
    await page.waitForFunction(() => moStatus && moStatus.outputs && moStatus.outputs[1] && moStatus.outputs[1].sink === "dac_b", null, { timeout: 15000 });
    await wait(500);

    // Átváltás a 2. kimenet szerkesztésére
    await page.click("#zoneBtns button:nth-child(2)");
    await wait(700);
    await page.click("#tabBtn-convolver");
    await wait(300);
    await page.evaluate(() => {
      setCtl("convAutogain", false);
      setCtl("convDry", -100);
      setCtl("convWet", 0);
      setCtl("convIrWidth", 100);
      sendConvolver();
    });
    await wait(300);
    await loadConvFiles([asymPath]);
    await wait(900);

    const stZ = engineState(1);
    check(stZ.ir && stZ.ir.channels === 4 && stZ.modules && stZ.modules.convolver === 1,
          `J6 2. zóna állapota a motorban: IR ${stZ.ir?.channels}ch, convolver=${stZ.modules?.convolver}`);

    const mz = measureTrueStereoLive("zone_j6", ["dac_a", "dac_b"]);
    const a = mz.dac_a;
    const b = mz.dac_b;
    const okZoneB = !b.err &&
      approx(b.ll_amp, 0.85, 0.08) &&
      b.lr_lag === 7 && approx(b.lr_amp, 0.51, 0.06) && Math.abs(b.lr_at_13) < 0.04 &&
      b.rl_lead_before_rr === 16 && approx(b.rl_amp, 0.34, 0.06) && Math.abs(b.rl_at_7) < 0.04 &&
      approx(b.rr_amp, 0.68, 0.08);
    const okMainClean = !a.err && a.lr_max_abs < 0.02 && a.rl_max_abs < 0.02;
    check(okZoneB && okMainClean,
          `J6 2. zóna (dac_b) true-stereo: LL=${b.ll_amp?.toFixed(3)}, LR lag=${b.lr_lag} amp=${b.lr_amp?.toFixed(3)}, ` +
          `RL lead=${b.rl_lead_before_rr} amp=${b.rl_amp?.toFixed(3)}, RR=${b.rr_amp?.toFixed(3)} | ` +
          `dac_a tiszta (áthallás max ${a.lr_max_abs?.toFixed(3)} / ${a.rl_max_abs?.toFixed(3)})`);
  }

  check(jsErrors.length === 0, "nincs JavaScript-hiba" + (jsErrors.length ? ": " + jsErrors.join(" | ") : ""));
  await browser.close();
  console.log(fails ? `\nSIKERTELEN (${fails} hiba)` : "\nMINDEN IMPORT ÉLŐ TESZT SIKERES (0 hiba)");
  process.exit(fails ? 1 : 0);
})().catch(e => {
  console.error(e);
  process.exit(2);
});
