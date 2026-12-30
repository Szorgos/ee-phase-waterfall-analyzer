// A Zenetár menüje, kijelölése, listaszerkesztője és Filmek füle a valódi felületen, valódi motorral: ami a képernyőn
// történik, azt külön WS-kapcsolaton a motortól is visszakérdezi.
// Indítás: AQ_ENGINE_PORT=<saját port> tests/live/multiout_live.sh <build> node tests/live/gui5_library_live.js
const { chromium } = require("playwright");
const fs = require("fs");
const path = require("path");
const uiUrl = require("./ui_url");
const port = process.env.AQ_PORT;
if (!/^\d+$/.test(port || "")) { console.error("AQ_PORT nincs megadva; a telepített motor portjára (47810) a teszt nem kapcsolódik."); process.exit(2); }

let fails = 0;
const check = (ok, msg, extra) => {
  console.log((ok ? "  [OK]   " : "  [HIBA] ") + msg + (ok || extra === undefined ? "" : ` – ${JSON.stringify(extra)}`));
  if (!ok) fails++;
};
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
async function until(f, ms = 8000) {
  const end = Date.now() + ms;
  for (;;) {
    const v = await f();
    if (v || Date.now() > end) return v;
    await wait(50);
  }
}

// Kitalált tár: két zenés mappa (az egyikben almappa és film), egy sorozat
const root = path.join(process.env.AQ_WORK || "/tmp", "zenetar-proba");
function song(...p) {
  const f = path.join(root, ...p), n = 8000, b = Buffer.alloc(44 + n * 2);
  b.write("RIFF", 0); b.writeUInt32LE(36 + n * 2, 4); b.write("WAVEfmt ", 8); b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(1, 22);
  b.writeUInt32LE(8000, 24); b.writeUInt32LE(16000, 28); b.writeUInt16LE(2, 32); b.writeUInt16LE(16, 34); b.write("data", 36); b.writeUInt32LE(n * 2, 40);
  fs.mkdirSync(path.dirname(f), { recursive: true });
  fs.writeFileSync(f, b);
}
function film(...p) { const f = path.join(root, ...p); fs.mkdirSync(path.dirname(f), { recursive: true }); fs.writeFileSync(f, "x"); }
for (const n of ["1 Hajnal", "2 Reggel", "10 Este"]) song("Jazz", `${n}.wav`);
song("Jazz", "Raadas", "Ejfel.wav");
film("Jazz", "3 Koncert.mkv");
for (const n of ["Alma", "Birs"]) song("Kamara", `${n}.wav`);
for (const n of ["S01E01", "S01E02", "S01E10", "S02E01"]) film("Kitalalt rev", `Kitalalt rev ${n}.mkv`);
film("Kitalalt film.mkv");
const ORDER = ["1 Hajnal", "2 Reggel", "3 Koncert", "10 Este", "Ejfel", "Alma", "Birs"];

(async () => {
  const browser = await chromium.launch({ args: ["--mute-audio"] });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on("pageerror", (e) => errors.push(e.message));
  await page.addInitScript(() => {
    try {
      for (const [k, v] of [["lang", "hu"], ["whatsnew_seen", "99.0.0"], ["upd_auto", "0"], ["theme", "studio-dark"]]) localStorage.setItem(`aqulify_${k}`, v);
    } catch (_e) {}
  });
  await page.goto(uiUrl(port));
  await page.waitForFunction(() => Boolean(window.__aqUi5Mounted), null, { timeout: 15000 });

  // A motor kérdezése a felülettől független kapcsolaton
  const key = fs.readFileSync(path.join(process.env.XDG_CONFIG_HOME, "aqulify", "bridge.key"), "utf8").trim();
  await page.evaluate(([p, k]) => new Promise((ok, no) => {
    const ws = new WebSocket(`ws://127.0.0.1:${p}/?key=${k}`);
    window.__got = [];
    ws.onmessage = (e) => { if (typeof e.data === "string") window.__got.push(JSON.parse(e.data)); };
    ws.onopen = () => { ws.send(JSON.stringify({ type: "hello", client: "gui5_library_live" })); ok(); };
    ws.onerror = no;
    window.__ask = async (kind, msg) => {
      const n = window.__got.length;
      ws.send(JSON.stringify(msg));
      for (let i = 0; i < 160; i++) { const m = window.__got.slice(n).find((x) => x.type === kind); if (m) return m; await new Promise((r) => setTimeout(r, 50)); }
      return null;
    };
  }), [port, key]);
  const ask = (kind, msg) => page.evaluate(([k, m]) => window.__ask(k, m), [kind, msg]);
  const caps = await until(() => page.evaluate(() => window.__got.find((m) => m.type === "state")?.caps));
  await ask("library", { type: "library_set_roots", roots: [root] });
  const ready = await until(async () => { const l = await ask("library", { type: "library_info" }); return l && !l.scanning && l.tracks === 6; }, 20000);
  check(ready && caps.includes("playlist_edit"), "a próbatár bejárva, a motor tudja a listaszerkesztést", caps);

  const names = async (id) => (await ask("playlist", { type: "playlist_get", id })).items.map((i) => i.title);
  const lists = async () => (await ask("playlists", { type: "playlist_list" })).items;
  const toast = (text) => page.locator(".aq-toast", { hasText: text }).first();
  const seen = async (locator, ms = 5000) => { try { await locator.waitFor({ state: "visible", timeout: ms }); return true; } catch { return false; } };
  const tab = (id) => page.click(`[data-testid="lib-subtab-${id}"]`);
  const tile = (name) => page.locator(".aq-zt-mcsempe", { hasText: name }).first();
  const row = (i) => page.locator(".aq-zt-esor").nth(i);
  const entry = (name) => page.getByRole("menuitem", { name }).first();

  console.log("[1] Két mappa kijelölve, új listába");
  await page.click("#tab-library");
  await tab("folders");
  await tile(path.basename(root)).locator(".aq-zt-mcsempe-fo").click();
  await seen(tile("Kamara"));
  await tile("Kamara").locator(".aq-zt-mcsempe-fo").click({ modifiers: ["Control"] });
  await tile("Jazz").locator(".aq-zt-mcsempe-fo").click();
  check((await page.locator('[data-testid="selection-bar"]').textContent()).includes("2 kijelölve"), "a sáv két elemet mutat");
  await page.click(".aq-zt-kijsav-lista");
  await entry("Új lista").click();
  await page.fill('[role="dialog"] input', "Próbalista");
  await page.click('[role="dialog"] button[type="submit"]');
  check(await seen(toast("Hozzáadva: Próbalista")), "a visszajelzés megjelent");
  const id = (await lists()).find((l) => l.name === "Próbalista")?.id;
  check(JSON.stringify(await names(id)) === JSON.stringify(ORDER), "almappával és filmmel együtt, a képernyő sorrendjében, számsorrendben", await names(id));

  console.log("[2] Jobb gomb: mappa meglévő listához, visszavonással");
  await tile("Kamara").click({ button: "right" });
  await entry("Listához adás").hover();
  await entry("Próbalista").click();
  await until(async () => (await names(id)).length === 9);
  check((await names(id)).length === 9, "a mappa két száma a lista végére került");
  await toast("Hozzáadva").locator('[data-testid="toast-action-btn"]').last().click();
  check(await until(async () => (await names(id)).length === 7), "a visszajelzés „Visszavonás” gombja kiveszi");

  console.log("[3] Szerkesztés: áthúzás, törlés, visszavonás");
  await tab("lists");
  await page.click(`[data-testid="playlist-row-${id}"] button`);
  await seen(row(6));
  const shelf = () => page.locator(`[data-testid="playlist-row-${id}"]`).textContent();
  const drag = async (from, to) => {
    const a = await row(from).locator(".aq-zt-fogo").boundingBox(), b = await row(to).boundingBox();
    await page.mouse.move(a.x + a.width / 2, a.y + a.height / 2);
    await page.mouse.down();
    await page.mouse.move(a.x + 20, (a.y + b.y) / 2, { steps: 4 });
    await page.mouse.move(a.x + 20, b.y + 4, { steps: 4 });
    const line = await page.locator(".aq-zt-ide").isVisible();
    await page.mouse.up();
    return line;
  };
  const same = async (want) => Boolean(await until(async () => JSON.stringify(await names(id)) === JSON.stringify(want)));
  const line = await drag(4, 1);
  check(line && (await same(["1 Hajnal", "Ejfel", "2 Reggel", "3 Koncert", "10 Este", "Alma", "Birs"])), "egy elem áthúzva, a vonal helyére", await names(id));
  await row(0).locator(".aq-zt-szam-fo").click({ modifiers: ["Control"] });
  await row(2).locator(".aq-zt-szam-fo").click({ modifiers: ["Control"] });
  await drag(2, 6);
  const moved = ["Ejfel", "3 Koncert", "10 Este", "Alma", "1 Hajnal", "2 Reggel", "Birs"];
  check(await same(moved), "két kijelölt elem együtt mozdul, a sorrendjük megmarad", await names(id));
  const picked = () => page.locator(".aq-zt-esor[data-picked] .aq-zt-tcim").allTextContents();
  check(JSON.stringify(await picked()) === JSON.stringify(["1 Hajnal", "2 Reggel"]), "a kijelölés a mozgatott elemeken maradt", await picked());
  await page.locator(".aq-zt-kijsav-torol").click();
  check(await same(["Ejfel", "3 Koncert", "10 Este", "Alma", "Birs"]), "a kijelöltek törlődtek");
  check((await picked()).length === 0 && (await until(async () => (await shelf()).includes("5 elem"))), "a kijelölés megszűnt, a polcon is 5 elem áll", await shelf());
  await toast("törölve a listából").locator('[data-testid="toast-action-btn"]').click();
  check((await same(moved)) && (await until(async () => (await shelf()).includes("7 elem"))), "visszavonva: a régi helyükre kerültek, a polcon 7 elem", await shelf());
  await row(3).locator(".aq-zt-szam-fo").focus();
  await page.keyboard.press("Control+z");
  check(await same(["1 Hajnal", "Ejfel", "2 Reggel", "3 Koncert", "10 Este", "Alma", "Birs"]), "Ctrl+Z: a mozgatás is visszavonható", await names(id));
  await row(0).locator(".aq-zt-szam-fo").focus();
  await page.keyboard.down("Alt");
  for (let i = 0; i < 6; i++) { await page.keyboard.press("ArrowDown"); await wait(120); }
  await page.keyboard.up("Alt");
  check((await same(["Ejfel", "2 Reggel", "3 Koncert", "10 Este", "Alma", "Birs", "1 Hajnal"])) && !(await toast("közben megváltozott").isVisible()), "Alt + nyíl többször: a fókusz viszi az elemet, hamis figyelmeztetés nélkül", await names(id));

  console.log("[4] Hozzáadás mappából a szerkesztőben");
  await page.click('[data-testid="btn-playlist-add"]');
  const panel = page.locator('[data-testid="playlist-add-panel"]');
  await panel.locator(".aq-zt-hsor-fo", { hasText: path.basename(root) }).click();
  await panel.locator(".aq-zt-hsor", { hasText: "Kitalalt film" }).getByRole("checkbox").click();
  await panel.locator(".aq-zt-hsor", { hasText: "Kamara" }).getByRole("checkbox").click();
  await page.click('[data-testid="btn-playlist-add-go"]');
  check(await until(async () => (await names(id)).length === 10 && (await page.locator(".aq-zt-esor").count()) === 10), "egy mappa és egy film a megnyitott lista végére került", await names(id));
  await page.click('[data-testid="btn-playlist-add-close"]');

  console.log("[5] Hiányzó fájl");
  fs.unlinkSync(path.join(root, "Jazz", "10 Este.wav"));
  await ask("library", { type: "library_rescan" });
  await until(async () => { const l = await ask("library", { type: "library_info" }); return !l.scanning && l.tracks === 5; }, 20000);
  await page.click(`[data-testid="playlist-row-${id}"] button`);
  check(await seen(page.locator(".aq-zt-esor[data-missing]", { hasText: "10 Este" })), "a törölt fájl hiányzóként látszik");
  await page.locator(".aq-zt-hianyzik button").click();
  check((await names(id)).length === 10, "a „Hiányzók törlése” előbb rákérdez");
  await page.locator('[role="alertdialog"] button', { hasText: "Hiányzók törlése" }).click();
  check(await until(async () => { const n = await names(id); return n.length === 9 && !n.includes("10 Este"); }), "csak a hiányzó került ki", await names(id));

  console.log("[6] Album és sorba tétel");
  await tab("albums");
  const album = page.locator('[data-testid^="album-card-"]').first();
  await seen(album);
  const before = (await names(id)).length;
  await album.click({ button: "right" });
  await entry("Listához adás").hover();
  await entry("Próbalista").click();
  check(await until(async () => (await names(id)).length > before), "album hozzáadása meglévő listához működik");
  await album.click({ button: "right" });
  await entry("A sor végére").click();
  check((await seen(toast("A sorba került"))) && (await ask("queue", { type: "queue_get" })).items.length > 0, "sorba tétel: visszajelzés a motor válasza után");

  if (caps.includes("films")) {
    console.log("[7] Filmek fül");
    await tab("films");
    check(await seen(page.locator('[data-testid="films-series"]', { hasText: "Kitalalt rev" })), "a sorozat egy kártyán");
    const card = await page.locator('[data-testid="films-series"]').textContent();
    check(card.includes("2 évad") && card.includes("4 rész") && card.includes("Még nem kezdted el"), "évadok, részek, állapot", card);
    await page.click('[data-testid="films-series"]');
    const parts = await page.locator('[data-testid="films-series-card"] .aq-zt-szam-n').allTextContents();
    check(JSON.stringify(parts) === JSON.stringify(["1", "2", "10"]), "az első évad részei számsorrendben", parts);
    const known = async () => (await ask("library_films", { type: "library_films", offset: 0, limit: 2000 }));
    const watched = async () => (await known()).items.filter((f) => f.watched).map((f) => f.episode ?? f.title);
    // Az első két rész máshol már megvolt: a sorozat onnan folytatódik
    const part = (i) => page.locator('[data-testid="films-series-card"] .aq-zt-szam').nth(i);
    for (const i of [0, 1]) {
      await part(i).click({ button: "right" });
      await entry("Megnézettnek jelölés").click();
      await until(async () => (await watched()).length === i + 1);
    }
    check(JSON.stringify(await watched()) === "[1,2]", "két rész megnézettnek jelölve a motorban", await watched());
    const play = page.locator('[data-testid="btn-series-play"]');
    check(await until(async () => (await play.textContent()).includes("1. évad 10. rész")), "a gomb a következő, 10. résszel folytatná", await play.textContent());
    await play.click();
    const now = async () => { const s = await ask("queue", { type: "queue_get" }); return { index: s.index, titles: s.items.map((x) => x.title) }; };
    const playing = await until(async () => { const s = await now(); return s.titles.length === 4 && s.index === 2 ? s : null; });
    check(Boolean(playing), "a sorozat mind a négy része a sorban, a 10. résztől", playing || (await now()));
    await page.click("#tab-library");
    await page.locator('[data-testid="films-series"]').click({ button: "right" });
    await entry("Elölről").click();
    check(await until(async () => (await now()).index === 0), "„Elölről”: az első résztől", await now());
    await ask("queue", { type: "queue_clear" });
    await page.click("#tab-library");
    await page.locator('[data-testid="films-series"]').click({ button: "right" });
    await entry("Még nem láttam").click();
    check(await until(async () => (await watched()).length === 0), "„Még nem láttam”: a jelölés az egész sorozatról lekerült");
    check(await seen(page.locator('[data-testid="films-series"]', { hasText: "Még nem kezdted el" })), "a kártya is frissült magától");

    await page.locator('[data-testid="films-film"]').first().click({ button: "right" });
    await entry("Listához adás").hover();
    const n = (await names(id)).length;
    await entry("Próbalista").click();
    check(await until(async () => (await names(id)).length === n + 1), "film a listába a Filmek fülről");
    for (const [mode, sel] of [["list", '[data-testid="films-detail"]'], ["folders", ".aq-zt-fut"]]) {
      await page.click(`[data-testid="btn-films-view-${mode}"]`);
      check(await seen(page.locator(sel).first()), `elrendezés: ${mode}`);
    }
  } else console.log("[7] Filmek fül: ez a motor nem ad filmlistát, kihagyva");

  check(errors.length === 0, "nincs hiba a felület konzolján", errors);
  await browser.close();
  console.log(fails === 0 ? "Zenetár élőben: minden rendben" : `Zenetár élőben: ${fails} hiba`);
  process.exit(fails === 0 ? 0 : 1);
})().catch((e) => { console.error("  [HIBA] " + (e.stack || e)); process.exit(1); });
