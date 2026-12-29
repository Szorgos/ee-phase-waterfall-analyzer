// Az 5.0 felület (gui5) több kimenet és zónaválasztó élő tesztje (data-testid alapján).
// Indítás: tests/live/multiout_live.sh <build> node tests/live/gui5_multiout_live.js
const { chromium } = require("playwright");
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
  await page.waitForSelector('[data-dsp-row="outputs"]', { timeout: 15000 });
  check(true, "a Kimenetek sor megjelenik a DSP-láncban (a motor jelzi a képességet)");

  // Kikapcsolt több kimenetnél nincs zónaválasztó
  const hasZoneBefore = (await page.locator('[data-testid="zone-bar"]').count()) > 0;
  check(!hasZoneBefore, "kikapcsolt több kimenetnél nincs zónaválasztó");

  // Kimenetek panel megnyitása és bekapcsolása
  await page.click('[data-dsp-row="outputs"] button:first-child');
  await page.waitForSelector('[data-testid="panel-outputs"]', { timeout: 5000 });
  // 5.1.1: a lenyíló panelben nincs saját kapcsoló, a modulsoré az egyetlen
  await page.click('[data-dsp-switch="outputs"]');
  await page.waitForSelector('[data-testid="select-mo-sink-1"] option[value="dac_b"]', {
    state: "attached",
    timeout: 15000,
  });
  check(true, "több kimenet bekapcsolva, DAC B megjelenik a 2. kimenet listájában");

  // 2. kimenet -> dac_b
  await page.selectOption('[data-testid="select-mo-sink-1"]', "dac_b");
  await page.waitForSelector('[data-testid="zone-bar"]', { timeout: 10000 });
  check(true, "DAC B kiválasztása után a zónaválasztó (zone-bar) megjelenik");

  // 2. zóna szerkesztése és visszaváltás 1. zónára
  await page.click('[data-testid="btn-mo-edit-zone-1"]');
  await wait(600);
  await page.waitForSelector('[data-testid="eq-inspector-panel"]', { timeout: 5000 });
  check(true, "2. zóna szerkesztésére váltva az EQ panel megnyílik");

  // Kikapcsolás
  await page.click('[data-dsp-row="outputs"] button:first-child');
  await page.waitForSelector('[data-testid="panel-outputs"]', { timeout: 5000 });
  await page.click('[data-dsp-switch="outputs"]');
  await wait(700);
  const hasZoneAfter = (await page.locator('[data-testid="zone-bar"]').count()) > 0;
  check(!hasZoneAfter, "több kimenet kikapcsolása után a zónaválasztó eltűnik");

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
