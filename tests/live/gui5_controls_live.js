// Az 5.0 felület (gui5) kezelőszerveinek élő tesztje (data-testid alapján):
// a valódi felületen kattint, és külön WS-kapcsolaton (get_state.py) a motor állapotából
// ellenőrzi, hogy minden beállítás odaért-e.
// Indítás: tests/live/multiout_live.sh <build> node tests/live/gui5_controls_live.js
const { chromium } = require("playwright");
const { execFileSync } = require("child_process");
const path = require("path");
const uiUrl = require("./ui_url");
const here = __dirname;
const port = process.env.AQ_PORT;
if (!/^\d+$/.test(port || "")) { console.error("AQ_PORT nincs megadva; a telepített motor portjára (47810) a teszt nem kapcsolódik. Add meg a saját portodat (pl. AQ_PORT=47892), vagy indítsd a tesztet a multiout_live.sh kereten át."); process.exit(2); }

let fails = 0;
const check = (ok, msg) => {
  console.log((ok ? "  [OK]   " : "  [HIBA] ") + msg);
  if (!ok) fails++;
};
const engine = () =>
  JSON.parse(
    execFileSync("python3", ["-I", path.join(here, "get_state.py")], { encoding: "utf8" })
      .trim()
      .split("\n")
      .pop()
  );
const wait = (ms) => new Promise((r) => setTimeout(r, ms));

(async () => {
  const browser = await chromium.launch({ args: ["--mute-audio"] });
  const page = await browser.newPage({ viewport: { width: 1366, height: 768 } });
  const errors = [];
  page.on("pageerror", (e) => errors.push(e.message));

  await page.addInitScript(() => {
    try {
      localStorage.setItem("aqulify_lang", "hu");
      localStorage.setItem("aqulify_whatsnew_seen", "99.0.0");
      localStorage.setItem("aqulify_upd_auto", "0");
      localStorage.setItem("aqulify_theme", "studio-dark");
    } catch (_e) {}
  });

  const url = uiUrl(port);
  await page.goto(url);
  await page.waitForFunction(
    () =>
      Boolean(window.__aqUi5Mounted) &&
      /[45]\./.test(document.querySelector('[data-testid="engine-version-text"]')?.textContent || ""),
    null,
    { timeout: 15000 }
  );
  await wait(700);
  check(true, "5.0 felület elindult és csatlakozott a motorhoz");

  // 1. Modulok be- és kikapcsolása a DSP-lánc kapcsolójával
  const mods = ["crossfeed", "convolver", "limiter", "bass", "mono", "autogain", "magic"];
  for (const m of mods) {
    await page.click(`[data-dsp-switch="${m}"]`);
    await wait(450);
    let st = engine();
    const on = st.modules && st.modules[m] === 1;
    await page.click(`[data-dsp-switch="${m}"]`);
    await wait(450);
    st = engine();
    const off = st.modules && st.modules[m] === 0;
    check(on && off, `${m}: a kapcsoló a motorban be (${on ? "1" : "?"}) és ki (${off ? "0" : "?"})`);
  }

  // 2. EQ kapcsoló és a Konvolverrel való kölcsönös kizárás
  await page.click('[data-dsp-switch="eq"]');
  await wait(450);
  let st = engine();
  check(st.modules && st.modules.eq === 1, "EQ: a lánc kapcsolója bekapcsolja a motorban");

  await page.click('[data-dsp-switch="convolver"]');
  await wait(500);
  st = engine();
  check(
    st.modules && st.modules.convolver === 1 && st.modules.eq === 0,
    "Konvolver bekapcsolásakor az EQ kikapcsol (kölcsönös kizárás)"
  );
  await page.click('[data-dsp-switch="convolver"]');
  await wait(350);

  // 3. EQ mód és Decramp
  await page.click('[data-dsp-row="eq"] button:first-child');
  await wait(250);
  for (const [v, name] of [
    ["1", "FIR"],
    ["2", "FFT"],
    ["0", "IIR"],
  ]) {
    await page.selectOption('[data-testid="select-eq-mode"]', v);
    await wait(450);
    st = engine();
    check(String(st.eqMode) === v, `EQ mód: ${name} (motor: ${st.eqMode})`);
  }

  // A Decramp a „További beállítások” lenyíló menüben van: előbb ki kell nyitni, a végén Esc zárja
  await page.click('[data-testid="btn-eq-more-menu"]');
  await page.waitForSelector('[data-testid="select-decramp"]', { state: "visible", timeout: 5000 });
  const decrampOpts = await page.$$eval('[data-testid="select-decramp"] option', (os) =>
    os.map((o) => o.value)
  );
  const curDec = String(engine().decramp ?? "0");
  const dVal = decrampOpts.find((v) => v !== curDec) || decrampOpts[0];
  await page.selectOption('[data-testid="select-decramp"]', dVal);
  await wait(450);
  st = engine();
  check(String(st.decramp) === dVal, `Decramp: ${dVal} (motor: ${st.decramp})`);
  await page.selectOption('[data-testid="select-decramp"]', decrampOpts[0]);
  await wait(250);
  await page.keyboard.press("Escape");
  await page.waitForSelector('[data-testid="eq-more-menu"]', { state: "hidden", timeout: 5000 });

  // 4. Előerősítés (Preamp)
  // A gépelt érték Enterre (vagy a mező elhagyásakor) kerül a motorba, félig beírt értéket nem küld
  await page.fill('[data-testid="input-preamp"]', "-4.5");
  await page.locator('[data-testid="input-preamp"]').press("Enter");
  await wait(500);
  st = engine();
  check(Math.abs(st.preamp + 4.5) < 0.05, `Előerősítés: -4,5 dB (motor: ${st.preamp})`);

  // 5. Crossfeed előbeállítás (nem kapcsolja be magától)
  await page.click('[data-dsp-row="crossfeed"] button:first-child');
  await wait(250);
  const cfBefore = engine().modules.crossfeed;
  await page.click('[data-testid="btn-cf-preset-1"]'); // Meier
  await wait(450);
  st = engine();
  check(
    st.crossfeedPreset !== undefined && st.modules.crossfeed === cfBefore,
    `Crossfeed előbeállítás: Meier (motor: ${JSON.stringify(st.crossfeedPreset)}), a modul állapota nem változott`
  );

  // 6. Mélyvágás: saját sor és kapcsoló (30 Hz)
  await page.click('[data-dsp-row="subsonic"] button:first-child');
  await wait(250);
  // S2c: „subsonic_1hz” képességű motornál 1 Hz-es számmező (Enterre küld), régebbinél a választó
  if (await page.$('[data-testid="input-mono-subsonic"]')) {
    if ((await page.getAttribute('[data-dsp-switch="subsonic"]', "aria-checked")) !== "true") await page.click('[data-dsp-switch="subsonic"]');
    await wait(250);
    await page.fill('[data-testid="input-mono-subsonic"]', "30");
    await page.press('[data-testid="input-mono-subsonic"]', "Enter");
  } else {
    await page.selectOption('[data-testid="select-mono-subsonic"]', "30");
  }
  await wait(450);
  st = engine();
  check(
    st.monoBass && st.monoBass.subsonicHz === 30,
    `Mélyvágás: 30 Hz (motor: ${st.monoBass && st.monoBass.subsonicHz})`
  );

  // 6b. Mono: javasolt beállítás (Bakelit: 100 %, mono 150 Hz-ig); a gomb aktív lesz, a mélyvágás (30 Hz) marad
  await page.click('[data-dsp-row="mono"] button:first-child');
  await wait(250);
  await page.click('[data-testid="btn-mono-preset-vinyl"]');
  await wait(450);
  st = engine();
  const mb = st.monoBass || {};
  const vinylPressed = await page.getAttribute('[data-testid="btn-mono-preset-vinyl"]', "aria-pressed");
  const musicPressed = await page.getAttribute('[data-testid="btn-mono-preset-music"]', "aria-pressed");
  check(
    mb.subsonicHz === 30 && mb.amount === 100 && mb.freqHz === 150 && vinylPressed === "true" && musicPressed === "false",
    `Mono javasolt beállítás: Bakelit (motor: ${mb.subsonicHz} Hz / ${mb.amount} % / ${mb.freqHz} Hz, gomb: ${vinylPressed})`
  );

  // 7. Munkaterületek bejárása Alt+1..5 gyorsbillentyűvel (F-019)
  await page.keyboard.press("Alt+2");
  await page.waitForSelector('[data-testid="lib-subtab-albums"]', { timeout: 4000 });
  await page.keyboard.press("Alt+3");
  await page.waitForSelector('[data-testid="now-playing-stage"]', { timeout: 4000 });
  await page.keyboard.press("Alt+4");
  await page.waitForSelector('[data-testid="tools-workspace"]', { timeout: 4000 });
  const toolCards = await page.locator('[data-testid^="tool-card-"]').count();
  check(toolCards === 7, `Eszközök munkaterület: ${toolCards} kártya (várt: 7)`);
  const sqCard = await page.locator('[data-testid="tool-card-soundquality"]').count();
  check(sqCard === 1, `Hangminőség-kártya megvan és egyedi (${sqCard}×)`);
  const cmpCard = await page.locator('[data-testid="tool-card-compare"]').count();
  check(cmpCard === 1, `Összevetés-kártya megvan és egyedi (${cmpCard}×)`);
  await page.keyboard.press("Alt+5");
  await page.waitForSelector('[data-testid="settings-workspace"]', { timeout: 4000 });
  await page.keyboard.press("Alt+1");
  await page.waitForSelector('[data-dsp-row="eq"]', { timeout: 4000 });
  check(true, "Alt+1..5 munkaterület-váltás hibamentes");

  // 8. Diagnosztikai FPS-kijelző alapból nincs a DOM-ban
  const hasFpsDefault = (await page.locator('[data-testid="diag-fps-badge"]').count()) > 0;
  check(!hasFpsDefault, "Diagnosztikai FPS-kijelző alapból ki van kapcsolva");

  check(
    errors.length === 0,
    "nincs JavaScript-hiba" + (errors.length ? ": " + errors.join(" | ") : "")
  );
  await browser.close();
  console.log(fails ? `\nSIKERTELEN (${fails} hiba)` : "\nMINDEN 5.0 KEZELŐSZERV-TESZT SIKERES (0 hiba)");
  process.exit(fails ? 1 : 0);
})().catch((e) => {
  console.error(e);
  process.exit(2);
});
