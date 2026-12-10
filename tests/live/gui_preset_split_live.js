// A régi (4.x) felület profil-automentése külön bal/jobb módban: a valódi felületen szerkeszt, és egy külön
// kapcsolaton a motorban tárolt profilokat ellenőrzi. Indítás: tests/live/multiout_live.sh <build> node tests/live/gui_preset_split_live.js
const { chromium } = require("playwright");
const { execFileSync } = require("child_process");
const path = require("path");
const here = __dirname;
let fails = 0;
const check = (ok, msg) => { console.log((ok ? "  [OK]   " : "  [HIBA] ") + msg); if (!ok) fails++; };
const engine = () => JSON.parse(execFileSync("python3", ["-I", path.join(here, "get_state.py")], { encoding: "utf8" }).trim());
const wait = ms => new Promise(r => setTimeout(r, ms));

const band = (freq, gain) => ({ type: 1, mode: 0, slope: 0, freq, gain, q: 1, width: 4 });
const split = (kind, extra) => Object.assign(
  { kind, bands: [band(100, 2)], bandsR: [band(1000, -1)], eqSplit: true, preamp: -6, eqMode: 0 }, extra);

(async () => {
  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 1600, height: 1000 } });
  await require("./gui_port")(page);
  const errors = [];
  page.on("pageerror", e => errors.push(e.message));
  /** Megvárja, amíg a motor ugyanazt a profil-dokumentumot tárolja, mint a felület, és azt adja vissza. */
  const stored = async () => {
    let doc;
    for (let i = 0; i < 40; i++) {
      doc = engine().presets;
      if (JSON.stringify(doc) === await page.evaluate(() => JSON.stringify(presetsDoc))) break;
      await wait(250);
    }
    return doc;
  };
  const ready = async () => {
    await page.waitForFunction(() => typeof isPipewireConnected !== "undefined" && isPipewireConnected && guiStateSynced, null, { timeout: 15000 });
    await wait(800);
  };
  await page.goto("file://" + path.resolve(here, "../../gui_integrated_system.html") + "?ui=4");
  await ready();

  /** Egyetlen profil a motorba, a felület újratöltése, majd a profil kiválasztása a legördülőből. */
  const load = async (entry) => {
    await page.evaluate(doc => pipewireWs.send(JSON.stringify({ type: "save_presets", data: JSON.stringify(doc) })),
                        { version: 1, active: null, presets: { Proba: entry } });
    for (let i = 0; i < 40 && !((engine().presets || {}).presets || {}).Proba; i++) await wait(250);
    await wait(400);
    await page.reload();
    await ready();
    await page.click("#tabBtn-eq");          // valódi kattintás: enélkül a felület nem ment automatikusan
    await page.selectOption("#selectPreset", "Proba");
    await wait(1800);
  };
  // A mentés 900 ms-os összevonás után indul; terhelt gépen ennél jóval később is lefuthat. Fix alvás helyett: ahol
  // mentést várunk, előbb a felület profil-dokumentumának változására várunk, majd mindenhol egy lapon belüli,
  // az összevonásnál későbbi időzítőre (egy újrarajzolás közben még egy mentést is ütemezhetett).
  const edit = async (button, selector, value, saves = true) => {
    if (button) await page.click(button);
    const before = await page.evaluate(() => JSON.stringify(presetsDoc));
    await page.fill(selector, value);
    if (saves) await page.waitForFunction(b => JSON.stringify(presetsDoc) !== b, before, { timeout: 20000 }).catch(() => {});
    await page.evaluate(() => new Promise(r => setTimeout(r, 2500)));
    return stored();
  };
  const near = (a, b) => typeof a === "number" && Math.abs(a - b) < 0.01;
  const others = doc => Object.keys(doc.presets).filter(n => n !== "Proba");

  // 1. Saját profil, csak a jobb csatorna
  await load(split("manual"));
  let doc = engine().presets;
  check(others(doc).length === 0 && near(doc.presets.Proba.bandsR[0].gain, -1), "betöltés módosítás nélkül nem írja át a profilt");
  doc = await edit("#btnEqChR", "#inputGain", "-4");
  let p = doc.presets.Proba;
  check(near(p.bandsR[0].gain, -4) && near(p.bands[0].gain, 2), `saját profil: a csak jobb oldali erősítés mentődik (J=${p.bandsR[0].gain}, B=${p.bands[0].gain})`);
  doc = await edit(null, "#inputFreq", "3000");
  p = doc.presets.Proba;
  check(near(p.bandsR[0].freq, 3000) && near(p.bands[0].freq, 100), `saját profil: a csak jobb oldali frekvencia mentődik (J=${p.bandsR[0].freq} Hz)`);

  // 2. Importált profil: a jobb oldali módosítás új profilba kerül, az eredeti marad
  await load(split("import"));
  doc = await edit("#btnEqChR", "#inputGain", "-1", false);
  check(others(doc).length === 0, "importált profil: változatlan jobb érték nem hoz létre új profilt");
  doc = await edit(null, "#inputGain", "-4");
  const copy = others(doc)[0];
  check(!!copy && doc.active === copy && near(doc.presets[copy].bandsR[0].gain, -4) && doc.presets[copy].kind === "manual",
        `importált profil: a jobb oldali módosítás saját másolatba kerül (${copy || "nincs"})`);
  check(near(doc.presets.Proba.bandsR[0].gain, -1) && near(doc.presets.Proba.bands[0].gain, 2), "importált profil: az eredeti változatlan");

  // 3. A külön B/J-t egy másik kliens kikapcsolja: a profilban nem maradhat régi jobb oldal
  await load(split("manual"));
  await page.evaluate(port => new Promise(done => {
    const other = new WebSocket("ws://127.0.0.1:" + port);
    other.onopen = () => {
      other.send(JSON.stringify({ type: "hello", client: "teszt" }));
      other.send(JSON.stringify({ type: "set_eq", bands: [{ type: 1, mode: 0, slope: 0, freq: 100, gain: 2, q: 1, width: 4 }], split: 0, preamp: -6 }));
      setTimeout(() => { other.close(); done(); }, 300);
    };
  }), process.env.AQ_PORT);
  await page.waitForFunction(() => eqSplit === false, null, { timeout: 10000 });
  doc = await edit(null, "#inputGain", "3");
  p = doc.presets.Proba;
  check(near(p.bands[0].gain, 3) && !p.eqSplit && !p.bandsR, `külön B/J nélkül mentve a profilból kikerül a régi jobb oldal (B=${p.bands[0].gain}, split=${!!p.eqSplit}, J=${p.bandsR ? p.bandsR[0].gain : "nincs"})`);

  // 4. Késleltetést tároló profil: a késleltetés magában is frissül (0 is)
  await load(split("manual", { delayLMs: 1, delayRMs: 0.5 }));
  await page.click("#tabBtn-outstage");
  doc = await edit(null, "#in-osDelayR", "0.7");
  p = doc.presets.Proba;
  check(near(p.delayLMs, 1) && near(p.delayRMs, 0.7), `a csak jobb oldali késleltetés mentődik (${p.delayLMs} / ${p.delayRMs} ms)`);
  doc = await edit(null, "#in-osDelayL", "0");
  check(near(doc.presets.Proba.delayLMs, 0), "a nullára állított késleltetés is mentődik");

  // 5. Késleltetést nem tároló profilhoz a késleltetés magában nem ír
  await load(split("manual"));
  await page.click("#tabBtn-outstage");
  doc = await edit(null, "#in-osDelayR", "2", false);
  check(doc.presets.Proba.delayLMs === undefined && doc.presets.Proba.delayRMs === undefined,
        "késleltetést nem tároló profilhoz a késleltetés magában nem ír");

  // 6. Zónaszerkesztés közben egy másik kliens profilt ment: a zóna módosítása nem írhat a fő kimenet profiljába
  await load(split("manual"));
  await page.click("#tabBtn-outputs");
  await page.waitForFunction(() => typeof moStatus !== "undefined" && moStatus, null, { timeout: 15000 });
  // A kimenet-beállítás a motor legutóbbi állapotüzenetéből épül: minden lépés után meg kell várni a választ,
  // különben a következő lépés a régi állapotot küldi vissza (pl. kikapcsolja a több kimenetet)
  if (!(await page.evaluate(() => moStatus.enabled === true))) await page.click("#btnMoToggle");
  await page.waitForFunction(() => moStatus && moStatus.enabled === true, null, { timeout: 30000 });
  await page.waitForSelector('#moTable tr[data-k="1"] .mo-sink option[value="dac_b"]', { state: "attached", timeout: 30000 });
  await page.selectOption('#moTable tr[data-k="1"] .mo-sink', "dac_b");
  await page.waitForFunction(() => moStatus && moStatus.outputs[1] && moStatus.outputs[1].sink === "dac_b", null, { timeout: 30000 });
  await page.selectOption("#moMode", "zones");
  await page.waitForFunction(() => moStatus && moStatus.enabled === true && moStatus.mode === "zones" && moStatus.outputs[1].sink === "dac_b", null, { timeout: 30000 });
  /** Egy másik kliens üzenete a motornak. */
  const fromOther = (msg) => page.evaluate(({ port, msg }) => new Promise(done => {
    const other = new WebSocket("ws://127.0.0.1:" + port);
    other.onopen = () => {
      other.send(JSON.stringify({ type: "hello", client: "teszt" }));
      other.send(JSON.stringify(msg));
      setTimeout(() => { other.close(); done(); }, 300);
    };
  }), { port: process.env.AQ_PORT, msg });
  await fromOther({ type: "set_eq", zone: 1, bands: [band(5000, 4)], split: 0, preamp: -6 });
  await page.evaluate(() => setEditZone(1));
  await page.waitForFunction(() => aqEditZone === 1 && nodes.length === 1 && nodes[0].freq === 5000, null, { timeout: 30000 });
  const other = engine().presets;
  other.presets.Masik = split("manual");
  await fromOther({ type: "save_presets", data: JSON.stringify(other) });
  await page.waitForFunction(() => !!presetsDoc.presets.Masik, null, { timeout: 15000 });
  await page.click("#tabBtn-eq");
  doc = await edit(null, "#inputGain", "7", false);
  p = doc.presets.Proba;
  check(near(p.bands[0].freq, 100) && near(p.bands[0].gain, 2) && near(p.bandsR[0].freq, 1000),
        `zónaszerkesztés más kliens mentése után: a fő profil érintetlen (${p.bands[0].freq} Hz / ${p.bands[0].gain} dB)`);
  await page.evaluate(() => setEditZone(0));
  await page.waitForFunction(() => aqEditZone === 0 && activePresetName === "Proba", null, { timeout: 15000 });
  check(true, "a fő kimenetre visszaváltva a fő profil az aktív");

  check(errors.length === 0, "nincs JS-hiba" + (errors.length ? ": " + errors.join(" | ") : ""));
  await browser.close();
  console.log(fails ? `\nSIKERTELEN (${fails} hiba)` : "\nMINDEN PROFILMENTÉSI TESZT SIKERES (0 hiba)");
  process.exit(fails ? 1 : 0);
})().catch(e => { console.error(e); process.exit(2); });
