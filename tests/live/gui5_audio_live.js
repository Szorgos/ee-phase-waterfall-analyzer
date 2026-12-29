// Az 5.0 felület (gui5) haladó hangkimenet-, felmintavételezés- és Csatornák (outstage) élő tesztje.
// Indítás: tests/live/multiout_live.sh <build> node tests/live/gui5_audio_live.js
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
const engineState = () =>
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

  await page.goto(uiUrl(port));
  await page.waitForFunction(
    () =>
      Boolean(window.__aqUi5Mounted) &&
      /[45]\./.test(document.querySelector('[data-testid="engine-version-text"]')?.textContent || ""),
    null,
    { timeout: 15000 }
  );
  await wait(700);

  // 1. Beállítások -> Kimenet fül: puffer, ébren tartás, forrást követő mintavétel
  console.log("5.0 Beállítások -> Kimenet");
  await page.click("#tab-settings");
  await page.waitForSelector('[data-testid="settings-workspace"]', { timeout: 5000 });
  await page.click('[data-testid="settings-subtab-output"]');
  await page.waitForSelector('[data-testid="ao-buffer-select"]', { timeout: 5000 });

  await page.selectOption('[data-testid="ao-buffer-select"]', "256");
  await page.check('[data-testid="ao-keepawake-chk"]');
  await page.selectOption('[data-testid="ao-ratemode-select"]', "follow");
  await wait(600);
  check(
    (await page.inputValue('[data-testid="ao-buffer-select"]')) === "256" &&
      (await page.isChecked('[data-testid="ao-keepawake-chk"]')) &&
      (await page.inputValue('[data-testid="ao-ratemode-select"]')) === "follow",
    "pufferméret (256), ébren tartás és forrást követő mintavétel beállítva"
  );

  // Visszaállítás alapértékre
  await page.selectOption('[data-testid="ao-ratemode-select"]', "system");
  await page.uncheck('[data-testid="ao-keepawake-chk"]');
  await page.selectOption('[data-testid="ao-buffer-select"]', "0");
  await wait(450);

  // 2. Beállítások -> Mintavételezés fül: felmintavételezés szabály és inline validáció (R16)
  console.log("5.0 Beállítások -> Mintavételezés");
  await page.click('[data-testid="settings-subtab-rate"]');
  await page.waitForSelector('[data-testid="ups-rule-select"]', { timeout: 5000 });
  await page.selectOption('[data-testid="ups-rule-select"]', "1"); // x2
  await wait(450);
  check((await page.inputValue('[data-testid="ups-rule-select"]')) === "1", "felmintavételezés ×2 beállítva");

  // Haladó szűrő: érvénytelen passband >= stopband inline hiba (R16)
  // A haladó szűrő gombja a „További beállítások” lenyitható részben van: előbb azt kell kinyitni
  await page.click('.aq-set-more:has([data-testid="btn-ups-advanced-toggle"]) > [data-testid="settings-more"]');
  await page.click('[data-testid="btn-ups-advanced-toggle"]');
  await page.waitForSelector('[data-testid="ups-passband-input"]', { timeout: 3000 });
  await page.fill('[data-testid="ups-passband-input"]', "105");
  await page.locator('[data-testid="ups-passband-input"]').blur();
  await wait(250);
  check(
    await page.isVisible('[data-testid="ups-filter-error"]'),
    "passband >= stopband esetén inline hibaüzenet jelenik meg (R16)"
  );
  await page.selectOption('[data-testid="ups-rule-select"]', "0");
  await wait(350);

  // 3. Hangzás -> Csatornák és dither (outstage)
  console.log("5.0 Hangzás -> Csatornák (outstage)");
  await page.click("#tab-sound");
  await page.waitForSelector('[data-dsp-row="outstage"]', { timeout: 5000 });
  await page.click('[data-dsp-row="outstage"] button:first-child');
  await page.waitForSelector('[data-testid="panel-outstage"]', { timeout: 5000 });

  await page.click('[data-dsp-switch="outstage"]');
  await page.fill('[data-testid="input-os-delay-l"]', "1.5");
  await page.fill('[data-testid="input-os-gain-r"]', "-3");
  await page.click('[data-testid="toggle-os-invert-r"]');
  await page.selectOption('[data-testid="select-os-dither"]', "2");
  await page.selectOption('[data-testid="select-os-bits"]', "16");
  await wait(800);

  const st = engineState();
  const o = st.outstage || {};
  check(st.modules && st.modules.outstage === 1, "outstage modul bekapcsolva a motorban");
  check(
    Math.abs((o.delayL || 0) - 1.5) < 1e-3 &&
      Math.abs((o.gainR || 0) + 3) < 1e-3 &&
      o.invertR === 1 &&
      o.dither === 2 &&
      o.bits === 16,
    `motor outstage állapota egyezik: ${JSON.stringify(o)}`
  );

  await page.click('[data-dsp-switch="outstage"]');
  await wait(500);
  check(engineState().modules.outstage === 0, "outstage kikapcsolás a felületről");

  check(
    errors.length === 0,
    "nincs JavaScript-hiba" + (errors.length ? ": " + errors.join(" | ") : "")
  );
  await browser.close();
  console.log(fails ? `${fails} HIBA` : "SIKERES");
  process.exit(fails ? 1 : 0);
})().catch((e) => {
  console.error(e);
  process.exit(1);
});
