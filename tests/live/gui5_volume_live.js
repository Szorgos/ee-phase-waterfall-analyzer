// Az 5.0 felület (gui5) lejátszósáv hangerő-csúszkájának élő tesztje (data-testid alapján).
// Indítás: tests/live/multiout_live.sh <build> node tests/live/gui5_volume_live.js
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
const pactl = (...a) =>
  execFileSync("pactl", a, { encoding: "utf8", env: Object.assign({}, process.env, { LC_ALL: "C" }) });
const volPct = () => {
  const m = /(\d+)%/.exec(pactl("get-sink-volume", "dac_a"));
  return m ? +m[1] : -1;
};
const muted = () => /yes/.test(pactl("get-sink-mute", "dac_a"));
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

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
    } catch (_e) {}
  });

  await page.goto(uiUrl(port));
  await page.waitForSelector('[data-testid="player-volume-slider"]', { timeout: 15000 });
  await sleep(600);
  check(true, "5.0 hangerő-csúszka látszik a lejátszósávban");

  // Hangerő 40%-ra a React controlled range slideren
  await page.evaluate(() => {
    const r = document.querySelector('[data-testid="player-volume-slider"]');
    const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value").set;
    setter.call(r, "40");
    r.dispatchEvent(new Event("input", { bubbles: true }));
    r.dispatchEvent(new Event("change", { bubbles: true }));
  });
  await sleep(900);
  check(volPct() === 40, `a csúszka 40%-ra: dac_a hangereje ${volPct()}%`);
  check(/40%/.test(await page.innerText('[data-testid="player-volume-pct"]')), "a felület 40%-ot mutat");

  // Némítás be és ki
  await page.click('[data-testid="player-mute"]');
  await sleep(700);
  check(muted(), "némítás gomb: dac_a némítva");
  await page.click('[data-testid="player-mute"]');
  await sleep(700);
  check(!muted() && volPct() === 40, "némítás feloldva, hangerő maradt 40%");

  // Külső hangerő-változás (pactl) követése
  pactl("set-sink-volume", "dac_a", "70%");
  await page.waitForFunction(
    () => /70%/.test(document.querySelector('[data-testid="player-volume-pct"]')?.textContent || ""),
    null,
    { timeout: 6000 }
  );
  check(true, "kívülről 70%-ra állítva: az 5.0 felület követi");

  // Egérgörgő a csúszka fölött: egy lépés felfelé = +1 %, a motoron át a nyelő hangerejéig
  const box = await page.locator('[data-testid="player-volume-slider"]').boundingBox();
  check(box && box.width >= 143, `a csúszka szélessége ${box ? Math.round(box.width) : "?"} px (144 kell)`);
  await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
  await page.mouse.wheel(0, -100);
  await sleep(900);
  check(volPct() === 71, `egy görgőlépés felfelé: dac_a hangereje ${volPct()}% (71 kell)`);
  check(/71%/.test(await page.innerText('[data-testid="player-volume-pct"]')), "a felület 71%-ot mutat");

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
