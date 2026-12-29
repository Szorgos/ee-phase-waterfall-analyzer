// Az 5.0 felület (gui5) EQ-import élő tesztje: túlvezérlés elleni automatikus preamp és a dB-skála igazítása.
// Indítás: tests/live/multiout_live.sh <build> node tests/live/gui5_import_live.js
// Mér is: 60 Hz-es, -3 dBFS csúcsú szinusz megy az aqulify_sink-re, a kimenet (dac_a null-nyelő) float32-ben
// rögzül. Túlvezérlésnél a 0 dBFS-en levágott jel csúcs/RMS aránya 3 dB alá esik; ép szinusznál kb. 3,01 dB.
const { chromium } = require("playwright");
const { execFileSync, spawn } = require("child_process");
const fs = require("fs");
const path = require("path");
const uiUrl = require("./ui_url");
const here = __dirname;
const port = process.env.AQ_PORT;
const work = process.env.AQ_WORK;
if (!/^\d+$/.test(port || "")) { console.error("AQ_PORT nincs megadva; a telepített motor portjára (47810) a teszt nem kapcsolódik. Add meg a saját portodat (pl. AQ_PORT=47892), vagy indítsd a tesztet a multiout_live.sh kereten át."); process.exit(2); }
if (!work) { console.error("AQ_WORK nincs megadva: a tesztet a multiout_live.sh kereten át indítsd."); process.exit(2); }

let fails = 0;
const check = (ok, msg) => {
  console.log((ok ? "  [OK]   " : "  [HIBA] ") + msg);
  if (!ok) fails++;
};
const engineState = () =>
  JSON.parse(
    execFileSync("python3", ["-I", path.join(here, "get_state.py")], { encoding: "utf8" })
      .trim()
      .split("\n")
      .pop()
  );
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
const SR = 48000;

/** Állapotra várás fix alvás helyett (terhelés mellett is stabil) */
async function waitEngine(pred, timeoutMs = 8000) {
  const t0 = Date.now();
  let st = engineState();
  while (!pred(st) && Date.now() - t0 < timeoutMs) {
    await wait(250);
    st = engineState();
  }
  return st;
}

/** 4 s-os, 60 Hz-es, -3 dBFS csúcsú sztereó float32 WAV */
function writeSine(file) {
  const n = SR * 4;
  const a = Math.pow(10, -3 / 20);
  const data = Buffer.alloc(n * 8);
  for (let i = 0; i < n; i++) {
    const v = a * Math.sin((2 * Math.PI * 60 * i) / SR);
    data.writeFloatLE(v, i * 8);
    data.writeFloatLE(v, i * 8 + 4);
  }
  const h = Buffer.alloc(44);
  h.write("RIFF", 0);
  h.writeUInt32LE(36 + data.length, 4);
  h.write("WAVEfmt ", 8);
  h.writeUInt32LE(16, 16);
  h.writeUInt16LE(3, 20); // IEEE float
  h.writeUInt16LE(2, 22);
  h.writeUInt32LE(SR, 24);
  h.writeUInt32LE(SR * 8, 28);
  h.writeUInt16LE(8, 32);
  h.writeUInt16LE(32, 34);
  h.write("data", 36);
  h.writeUInt32LE(data.length, 40);
  fs.writeFileSync(file, Buffer.concat([h, data]));
}

/** Lejátszás a motoron át (null-nyelő, néma), a kimenet rögzítése; a középső 2 s csúcsa és RMS-e dBFS-ben */
async function measure(label) {
  const sig = path.join(work, "sine60_m3.wav");
  if (!fs.existsSync(sig)) writeSine(sig);
  const recPath = path.join(work, `rec_${label}.wav`);
  const rec = spawn(
    "pw-record",
    ["--target", "dac_a", "-P", "{ stream.capture.sink = true }", "--rate", String(SR), "--channels", "2", "--format", "f32", recPath],
    { stdio: "ignore" }
  );
  await wait(800);
  execFileSync("pw-play", ["--target", "aqulify_sink", sig]);
  await wait(300);
  const done = new Promise((r) => rec.once("exit", r));
  rec.kill("SIGTERM");
  await done;
  const raw = fs.readFileSync(recPath);
  fs.unlinkSync(recPath);
  const di = raw.indexOf("data");
  const body = di >= 0 ? raw.subarray(di + 8) : Buffer.alloc(0);
  const frames = Math.floor(body.length / 8);
  let start = 0;
  while (start < frames && Math.abs(body.readFloatLE(start * 8)) <= 0.01) start++;
  const from = start + SR / 2;
  const to = Math.min(frames, from + 2 * SR);
  let pk = 0;
  let sq = 0;
  for (let i = from; i < to; i++) {
    const v = body.readFloatLE(i * 8);
    pk = Math.max(pk, Math.abs(v));
    sq += v * v;
  }
  const count = Math.max(0, to - from);
  const db = (x) => (x > 1e-9 ? 20 * Math.log10(x) : -999);
  return { peakDb: db(pk), rmsDb: db(Math.sqrt(sq / Math.max(1, count))), samples: count };
}

async function importText(page, text) {
  await page.click('[data-testid="btn-toolbar-import"]');
  await page.waitForSelector('[data-testid="dialog-import-autoeq"]', { timeout: 5000 });
  await page.click('[data-testid="import-tab-manual"]');
  await page.fill('[data-testid="manual-eq-textarea"]', text);
  await page.click('[data-testid="btn-manual-apply"]');
  await page.waitForFunction(
    () => /Preamp/.test(document.querySelector('[data-testid="manual-feedback"]')?.textContent || ""),
    null,
    { timeout: 5000 }
  );
  const fb = await page.textContent('[data-testid="manual-feedback"]');
  await page.keyboard.press("Escape");
  await page.waitForSelector('[data-testid="dialog-import-autoeq"]', { state: "detached", timeout: 5000 }).catch(() => {});
  return fb || "";
}

async function openEqInspector(page) {
  if (await page.isVisible('[data-testid="eq-inspector-panel"]')) return;
  await page.click('[data-dsp-row="eq"] button:first-child');
  await page.waitForSelector('[data-testid="eq-inspector-panel"]', { timeout: 5000 });
}

const dbRange = (page) => page.getAttribute('[data-testid="select-eq-db-range"]', "data-range");

(async () => {
  const browser = await chromium.launch({ args: ["--mute-audio"] });
  const page = await browser.newPage({ viewport: { width: 1600, height: 1000 } });
  const errors = [];
  page.on("pageerror", (e) => errors.push(e.message));
  await page.addInitScript(() => {
    try {
      localStorage.setItem("aqulify_lang", "hu");
      localStorage.setItem("aqulify_whatsnew_seen", "99.0.0");
      localStorage.setItem("aqulify_upd_auto", "0");
      localStorage.setItem("aqulify_upd_auto", "0");
    } catch (_e) {}
  });
  await page.goto(uiUrl(port));
  await page.waitForFunction(
    () =>
      Boolean(window.__aqUi5Mounted) &&
      /[45]\./.test(document.querySelector('[data-testid="engine-version-text"]')?.textContent || ""),
    null,
    { timeout: 20000 }
  );
  await wait(700);
  await page.click("#tab-sound");
  // A dB-skála választója a zárt „Nézet” menüben van; a teszt csak a data-range attribútumát olvassa
  await page.waitForSelector('[data-testid="select-eq-db-range"]', { state: "attached", timeout: 5000 });

  // 1. A régi felület tesztfájlja: a fájl -6,2 dB-es preampja kevés a görbecsúcshoz, -8,5 dB kell (gui_import_live.js)
  console.log("5.0 import: kevés preamp a fájlban");
  const txt01 = fs.readFileSync(path.join(here, "../data/import/01-parametrikus.txt"), "utf8");
  let fb = await importText(page, txt01);
  let st = await waitEngine(
    (s) => Math.abs((s.preamp ?? 0) + 8.5) < 0.01 && Number(s.modules && s.modules.limiter) === 1
  );
  check(Math.abs(st.preamp + 8.5) < 0.01, `01-parametrikus.txt: a motor preampja -8,5 dB (kapott: ${st.preamp})`);
  check(/-6\.2/.test(fb) && /védelem/.test(fb), `a visszajelzés megnevezi az eredeti -6,2 dB-t (${fb.trim()})`);
  check(Number(st.modules && st.modules.limiter) === 1, `negatív preampnál a limiter bekapcsol (motor: ${st.modules && st.modules.limiter})`);

  // 2. Nagy kiemelés kevés preamppal: a skála is igazodik (nem marad ±12)
  console.log("5.0 import: +16 dB-es kiemelés, Preamp -2 dB");
  fb = await importText(page, "Preamp: -2.0 dB\nFilter 1: ON LSC Fc 105 Hz Gain 16.0 dB Q 0.71\n");
  st = await waitEngine((s) => (s.preamp ?? 0) <= -16);
  check(st.preamp <= -16, `a preamp a görbecsúcs alá kerül (motor: ${st.preamp} dB)`);
  const range = Number(await dbRange(page));
  check(Number.isFinite(range) && range !== 12 && range >= 16, `a ±dB-skála a görbéhez igazodott (±${range} dB)`);

  // 3. Kézi szerkesztés: a sáv 16 → 10 dB-re csökken, az automatikus preamp visszafelé is követi
  console.log("5.0 kézi szerkesztés: a preamp követi a görbét");
  await openEqInspector(page);
  await page.fill('[data-testid="input-band-gain"]', "10");
  await page.locator('[data-testid="input-band-gain"]').press("Enter");
  st = await waitEngine((s) => (s.preamp ?? 0) > -12);
  check(st.preamp > -12 && st.preamp <= -10, `+10 dB-nél a preamp ${st.preamp} dB (≤ -10, > -12)`);
  await page.fill('[data-testid="input-band-gain"]', "16");
  await page.locator('[data-testid="input-band-gain"]').press("Enter");
  st = await waitEngine((s) => (s.preamp ?? 0) <= -16);
  check(st.preamp <= -16, `vissza +16 dB-re: a preamp ${st.preamp} dB`);

  // 4. Mérés limiter nélkül: a kimenet nem vág (0 dBFS alatt, ép szinusz)
  console.log("5.0 mérés: kimenet a limiter nélkül");
  if (Number(st.modules && st.modules.limiter) === 1) {
    await page.click('[data-dsp-switch="limiter"]');
    st = await waitEngine((s) => Number(s.modules && s.modules.limiter) === 0);
  }
  check(Number(st.modules && st.modules.limiter) === 0, "a limiter kikapcsolva (a nyers lánc mérése)");
  const m = await measure("eq16");
  const crest = m.peakDb - m.rmsDb;
  console.log(`  mérés: csúcs ${m.peakDb.toFixed(2)} dBFS, RMS ${m.rmsDb.toFixed(2)} dBFS, ${m.samples} minta`);
  check(m.samples > SR, "van elég rögzített minta");
  check(m.peakDb > -30, "a jel átjut a láncon");
  check(m.peakDb <= 0, `a mért csúcs ≤ 0 dBFS (${m.peakDb.toFixed(2)})`);
  check(crest > 2.7 && crest < 3.4, `nincs vágás: csúcs/RMS ${crest.toFixed(2)} dB (ép szinusz ≈ 3,01)`);

  check(errors.length === 0, `nincs oldalhiba (${JSON.stringify(errors)})`);
  await browser.close();
  console.log(fails === 0 ? "5.0 IMPORT ÉLŐ TESZT SIKERES" : `5.0 IMPORT ÉLŐ TESZT: ${fails} HIBA`);
  process.exit(fails === 0 ? 0 : 1);
})().catch((e) => {
  console.error(e);
  process.exit(1);
});
