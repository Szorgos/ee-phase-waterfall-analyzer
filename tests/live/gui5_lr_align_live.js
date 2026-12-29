// Bal–jobb igazítás élőben, a felület útján: valódi motor, valódi mérés, utánzott szoba. A szoba egy PipeWire-szűrő: a motor
// kimenetét (dac_a) veszi fel, a jobb oldalt 0,5 ms-mal később és 3 dB-lel halkabban adja, és egy „mikrofonra” (dac_b) keveri. A felület
// kérdez, a gomb beállít, az ellenőrző mérés visszaméri, a szobakorrekció alkalmazása és visszavonása után is marad, végül visszavonjuk.
// Hang nem szól (null-kimenetek). Indítás: tests/live/multiout_live.sh <build> node tests/live/gui5_lr_align_live.js
const { chromium } = require("playwright");
const { execFileSync, spawn } = require("child_process");
const fs = require("fs");
const path = require("path");
const uiUrl = require("./ui_url");
const port = process.env.AQ_PORT, work = process.env.AQ_WORK;
if (!/^\d+$/.test(port || "") || !work) { console.error("AQ_PORT / AQ_WORK nincs megadva; indítsd a multiout_live.sh kereten át."); process.exit(2); }

let fails = 0;
const check = (ok, msg) => { console.log((ok ? "  [OK]   " : "  [HIBA] ") + msg); if (!ok) fails++; return ok; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
const engine = () => JSON.parse(execFileSync("python3", ["-I", path.join(__dirname, "get_state.py")], { encoding: "utf8" }).trim().split("\n").pop());

/** Egycsatornás, 48 kHz-es, 32 bites lebegőpontos WAV: egyetlen impulzus. */
function impulse(file, delay, gain) {
  const n = 256, b = Buffer.alloc(44 + n * 4);
  b.write("RIFF", 0); b.writeUInt32LE(36 + n * 4, 4); b.write("WAVEfmt ", 8); b.writeUInt32LE(16, 16); b.writeUInt16LE(3, 20); b.writeUInt16LE(1, 22);
  b.writeUInt32LE(48000, 24); b.writeUInt32LE(48000 * 4, 28); b.writeUInt16LE(4, 32); b.writeUInt16LE(32, 34); b.write("data", 36); b.writeUInt32LE(n * 4, 40);
  b.writeFloatLE(gain, 44 + delay * 4);
  fs.writeFileSync(file, b);
}
const LATE_MS = 0.5, QUIET_DB = -3;

function startRoom() {
  impulse(path.join(work, "bal.wav"), 8, 0.5);
  impulse(path.join(work, "jobb.wav"), 8 + Math.round(LATE_MS * 48), 0.5 * 10 ** (QUIET_DB / 20));
  const conf = path.join(work, "szoba.conf");
  fs.writeFileSync(conf, `
context.properties = { log.level = 2 }
context.spa-libs = { audio.convert.* = audioconvert/libspa-audioconvert support.* = support/libspa-support }
context.modules = [
  { name = libpipewire-module-protocol-native }
  { name = libpipewire-module-client-node }
  { name = libpipewire-module-adapter }
  { name = libpipewire-module-filter-chain
    args = {
      node.description = "Utánzott szoba"
      audio.rate = 48000
      filter.graph = {
        nodes = [
          { type = builtin name = bal label = convolver config = { filename = "${work}/bal.wav" } }
          { type = builtin name = jobb label = convolver config = { filename = "${work}/jobb.wav" } }
          { type = builtin name = mikrofon label = mixer control = { "Gain 1" = 1.0 "Gain 2" = 1.0 } }
        ]
        links = [ { output = "bal:Out" input = "mikrofon:In 1" } { output = "jobb:Out" input = "mikrofon:In 2" } ]
        inputs = [ "bal:In" "jobb:In" ]
        outputs = [ "mikrofon:Out" ]
      }
      capture.props = { node.name = "szoba_be" audio.position = [ FL FR ] stream.capture.sink = true target.object = "dac_a" node.dont-reconnect = true }
      playback.props = { node.name = "szoba_ki" audio.position = [ MONO ] target.object = "dac_b" node.dont-reconnect = true }
    }
  }
]
`);
  const log = fs.openSync(path.join(work, "szoba.log"), "w");
  return spawn("pipewire", ["-c", conf], { stdio: ["ignore", log, log] });
}

(async () => {
  const room = startRoom();
  await wait(1500);
  check(room.exitCode === null, "az utánzott szoba fut");
  const browser = await chromium.launch({ args: ["--mute-audio"] });
  const page = await browser.newPage({ viewport: { width: 1440, height: 960 } });
  page.setDefaultTimeout(8000);
  const errors = [];
  page.on("pageerror", (e) => errors.push(e.message));
  await page.addInitScript(() => {
    localStorage.setItem("aqulify_lang", "hu");
    localStorage.setItem("aqulify_whatsnew_seen", "99.0.0");
    localStorage.setItem("aqulify_upd_auto", "0");
    localStorage.setItem("aqulify_main_view", "tools");
    window.__res = [];
    const W = WebSocket;
    window.WebSocket = class extends W {
      constructor(...a) {
        super(...a);
        window.__ws = this;
        this.addEventListener("message", (e) => {
          if (typeof e.data !== "string") return;
          const m = JSON.parse(e.data);
          if (m.type === "measurement_result" || m.type === "measurement_error") window.__res.push(m);
        });
      }
    };
  });
  try {
    await page.goto(uiUrl(port));
    await page.waitForFunction(() => Boolean(window.__aqUi5Mounted) && /\d\./.test(document.querySelector('[data-testid="engine-version-text"]')?.textContent || ""), null, { timeout: 15000 });
    const measure = async (verify) => {
      const n = await page.evaluate(() => window.__res.length);
      await page.evaluate((v) => window.__ws.send(JSON.stringify({ type: "start_measurement", channel: "both", duration: 3, level_db: -12, input_device: "dac_b", keep_ir: true, ...(v ? { verify: true } : {}) })), verify);
      await page.waitForFunction((k) => window.__res.length > k, n, { timeout: 60000 });
      return page.evaluate(() => window.__res.at(-1));
    };
    const strip = () => page.evaluate(() => ({ state: document.querySelector('[data-testid="lral"]')?.dataset.state ?? null, title: document.querySelector('[data-testid="lral-title"]')?.textContent ?? "", text: document.querySelector('[data-testid="lral-text"]')?.textContent ?? "" }));
    const state = async (want) => { await page.waitForSelector(`[data-testid="lral"][data-state="${want}"]`, { timeout: 8000 }).catch(() => {}); return strip(); };
    const heard = () => { const s = engine(); return { on: s.modules.outstage === 1, ...s.outstage }; };
    const is = (h, dl, dr, gl, gr) => h.on && Math.abs(h.delayL - dl) < 0.06 && Math.abs(h.delayR - dr) < 0.011 && Math.abs(h.gainL - gl) < 0.3 && Math.abs(h.gainR - gr) < 0.011;
    const show = (h) => `${h.on ? "be" : "ki"}, késés ${h.delayL} / ${h.delayR} ms, szint ${h.gainL} / ${h.gainR} dB`;
    const shot = async (name) => { if (process.env.AQ_SHOTS) await page.screenshot({ path: path.join(process.env.AQ_SHOTS, name + ".png") }); };

    console.log("[1] Mérés és kérdés");
    const raw = await measure(false);
    const p = raw.points?.[0] ?? {};
    if (!check(raw.type === "measurement_result", `mérés: ${raw.type} ${raw.error ?? ""} ${raw.message ?? ""}`)) throw new Error("nincs mérés");
    check(Math.abs(p.lr_delay_ms - LATE_MS) < 0.05 && Math.abs(p.lr_level_diff_db - QUIET_DB) < 0.3, `a szoba különbsége: ${p.lr_delay_ms} ms, ${p.lr_level_diff_db} dB (várt ${LATE_MS} ms, ${QUIET_DB} dB)`);
    await page.click('[data-testid="btn-tool-room"]');
    let s = await state("ask");
    check(s.state === "ask" && /^A jobb hangfal 0,(4[5-9]|5[0-5]) ms-mal később szól, és (2,[7-9]|3,[0-3]) dB-lel halkabb\. Kiegyenlítsem\?$/.test(s.title), `a kérdés: ${s.title || s.state}`);
    await shot("1-kerdes");

    console.log("[2] Kiegyenlítés");
    await page.click('[data-testid="btn-lral-apply"]');
    s = await state("done");
    let h = heard();
    check(s.state === "done" && is(h, LATE_MS, 0, QUIET_DB, 0), `a motorban: ${show(h)}`);

    console.log("[3] Ellenőrző mérés");
    const ver = await measure(true);
    const v = ver.verify_points?.[0] ?? {};
    check(Math.abs(v.lr_delay_ms) < 0.05 && Math.abs(v.lr_level_diff_db) < 0.2, `visszamérve: ${v.lr_delay_ms} ms, ${v.lr_level_diff_db} dB`);
    await wait(300);
    s = await strip();
    check(/Visszamérve: előtte .* most 0,0\d ms · 0,[01] dB\./.test(s.text), `a sáv: ${s.text}`);
    await shot("2-visszamerve");

    console.log("[4] Szobakorrekció alkalmazása és visszavonása");
    // Az alkalmazás az oldalsó panelen van; csukott panelnél a kártya gombja nyitja
    if (!(await page.isVisible('[data-testid="btn-room-apply"]'))) await page.click('[data-testid="btn-res-details"], [data-testid="btn-res-simple-details"]');
    await page.waitForSelector('[data-testid="btn-room-apply"]', { timeout: 5000 });
    await page.click('[data-testid="btn-room-apply"]');
    await wait(1500);
    h = heard();
    s = await strip();
    check(engine().modules.eq === 1 && is(h, LATE_MS, 0, QUIET_DB, 0) && s.state === "done", `alkalmazás után: ${show(h)}; a sáv: ${s.state}`);
    await page.click('[data-testid="btn-room-undo"]');
    await wait(1500);
    h = heard();
    s = await strip();
    check(is(h, LATE_MS, 0, QUIET_DB, 0) && s.state === "done", `visszavonás után: ${show(h)}; a sáv: ${s.state}`);

    console.log("[5] Az igazítás visszavonása");
    await page.click('[data-testid="btn-lral-undo"]');
    s = await state("ask");
    h = heard();
    check(!h.on && h.delayL === 0 && h.delayR === 0 && h.gainL === 0 && h.gainR === 0 && s.state === "ask", `a motorban: ${show(h)}; a sáv: ${s.state}`);
    check(errors.length === 0, `nincs hiba a lapon ${errors.join("; ")}`);
  } catch (e) {
    check(false, String(e));
  }
  await browser.close();
  room.kill();
  console.log(fails ? `${fails} HIBA` : "MINDEN RENDBEN");
  process.exit(fails ? 1 : 0);
})();