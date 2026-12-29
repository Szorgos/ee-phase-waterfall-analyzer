// M6 SoundQualityCard élő tesztje (Hangminőség fokozatválasztó)
// Indítás: node tests/live/gui5_quality_live.js (AQ_PORT=47899)
const { chromium } = require("playwright");
const { execFileSync } = require("child_process");
const path = require("path");
const fs = require("fs");
const uiUrl = require("./ui_url");

const here = __dirname;
const port = process.env.AQ_PORT || "47899";
let fails = 0;

const check = (ok, msg) => {
  console.log((ok ? "  [OK]   " : "  [HIBA] ") + msg);
  if (!ok) fails++;
};

const engine = () =>
  JSON.parse(
    execFileSync("python3", ["-I", path.join(here, "get_state.py")], {
      encoding: "utf8",
      env: { ...process.env, AQ_PORT: port },
    })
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

  // Kapcsolat és mountolás
  await page.waitForFunction(
    () =>
      Boolean(window.__aqUi5Mounted) &&
      /[45]\./.test(
        document.querySelector('[data-testid="engine-version-text"]')?.textContent || ""
      ),
    null,
    { timeout: 15000 }
  );
  await wait(700);
  check(true, "5.0 felület elindult és csatlakozott (port " + port + ")");

  // 1. Kezdeti state.quality lekérdezése
  let st = engine();
  check(!!st.quality, "state.quality megvan a motor válaszában");
  console.log("  state.quality.tier:", st.quality?.tier, "undo:", st.quality?.undo);

  // 2. ToolsView megnyitása és 6. kártya ellenőrzése (tab id="tab-tools")
  await page.click("#tab-tools");
  await wait(400);
  const sqCard = page.locator('[data-testid="tool-card-soundquality"]');
  const sqVisible = (await sqCard.count()) > 0;
  check(sqVisible, "SoundQualityCard (6. kártya) látható a ToolsView-ban");

  // Képernyőkép a kártyáról
  const ssDir = path.resolve(
    here,
    "../../_eszkozok/live-screenshots"
  );
  fs.mkdirSync(ssDir, { recursive: true });
  const ssCard = path.join(ssDir, "sq-card-dark.png");
  await page.screenshot({ path: ssCard });
  console.log("  Képernyőkép:", ssCard);

  // 3. SoundQualityDialog megnyitása
  if (sqVisible) {
    const openBtn = page.locator('[data-testid="btn-tool-soundquality"]');
    await openBtn.click();
    await wait(600);
    const dialog = page.locator('[role="dialog"]');
    check((await dialog.count()) > 0, "SoundQualityDialog megnyílt");

    const ssDialog = path.join(ssDir, "sq-dialog-dark.png");
    await page.screenshot({ path: ssDialog });
    console.log("  Képernyőkép:", ssDialog);

    // 4. Fokozatváltás: low
    const tierBtns = dialog.locator("button[aria-pressed]");
    const btnCount = await tierBtns.count();
    check(btnCount >= 3, "Három fokozatgomb van (" + btnCount + ")");

    // Első gomb = low
    if (btnCount >= 1) {
      await tierBtns.nth(0).click();
      await wait(1200);
      st = engine();
      check(st.quality?.tier === "low", "Motor tier = low a set_quality_tier után");
      check(st.quality?.undo === true, "Motor undo = true");
      console.log("  motor tier:", st.quality?.tier, "undo:", st.quality?.undo);
    }

    // 5. Visszavonás (undo)
    const undoBtn = page.locator('[data-testid="btn-undo-quality"]');
    if ((await undoBtn.count()) > 0) {
      const originalTier = st.quality?.tier;
      await undoBtn.click();
      await wait(1200);
      st = engine();
      const restored = st.quality?.tier !== "low" || st.quality?.undo === false;
      check(restored, "undo_quality_tier visszaállított (tier=" + st.quality?.tier + " undo=" + st.quality?.undo + ")");
    } else {
      check(false, "undo gomb nem látható");
    }

    // Képernyőkép visszaállítás után
    const ssUndo = path.join(ssDir, "sq-dialog-undo.png");
    await page.screenshot({ path: ssUndo });
    console.log("  Képernyőkép:", ssUndo);

    // Dialóg bezárása Escape-pel
    await page.keyboard.press("Escape");
    await wait(300);
  }

  // 6. Magyar felirat ellenőrzése
  if (sqVisible) {
    const cardText = await sqCard.textContent();
    const hasHu =
      cardText?.includes("Hangminőség") || cardText?.includes("minőség") || cardText?.includes("fokozat");
    check(hasHu, "Magyar felirat szerepel a kártyán ('" + cardText?.slice(0, 60) + "')");
  }

  // 7. JS hibák
  check(errors.length === 0, "Nincsenek JavaScript-hibák (" + errors.length + " db)");
  if (errors.length > 0) {
    for (const e of errors) console.log("  JS hiba:", e);
  }

  await browser.close();
  console.log("\nEredmény:", fails === 0 ? "SIKERES" : fails + " SIKERTELEN ELLENŐRZÉS");
  process.exit(fails > 0 ? 1 : 0);
})();
