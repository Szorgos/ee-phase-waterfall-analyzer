// A régi (4.x) felület „Hálózati lejátszók” blokkjának élő tesztje (streamer-felderítés, 1. fázis: csak felismerés).
// A valódi felület (Playwright) a tesztkörnyezet motorjához csatlakozik, a Keresés gomb discover_streamers kérést
// küld, a motor a helyi hálón SSDP-vel keres, és az ál-streamer (fake_streamer.py, a gép magáncímén) válaszol.
// Ellenőrzi: a lista sorait (név szövegként, gyártó, cím), a címkéket (névvel csak UPnP/DLNA és OpenHome, minden más
// általános címke), hogy a motor saját vevője nem jelenik meg, a nyelvváltást és az üres eredményt.
// Indítás: tests/live/multiout_live.sh <build> node tests/live/gui_streamers_live.js
const { chromium } = require("playwright");
const { spawn } = require("child_process");
const fs = require("fs");
const path = require("path");
const here = __dirname;
const repo = path.resolve(here, "../..");
// Alapérték szándékosan nincs: a 47810-es port a telepített motoré. A port ellenőrzése minden kapcsolódás előtt fut.
if (!/^\d+$/.test(process.env.AQ_PORT || "")) { console.error("AQ_PORT nincs megadva; a telepített motor portjára (47810) a teszt nem kapcsolódik. Add meg a saját portodat (pl. AQ_PORT=47892), vagy indítsd a tesztet a multiout_live.sh kereten át."); process.exit(2); }
const port = process.env.AQ_PORT;
let fails = 0;
const check = (ok, msg) => { console.log((ok ? "  [OK]   " : "  [HIBA] ") + msg); if (!ok) fails++; };
const shots = process.env.AQ_SHOTS || process.env.AQ_WORK || here;

function startFake() {
  return new Promise((resolve, reject) => {
    const p = spawn("python3", ["-I", path.join(here, "fake_streamer.py")], { stdio: ["ignore", "pipe", "inherit"] });
    let buf = "";
    const to = setTimeout(() => reject(new Error("az ál-streamer nem indult el")), 5000);
    p.stdout.on("data", d => {
      buf += d;
      const m = /READY (\S+) (\d+)/.exec(buf);
      if (m) { clearTimeout(to); resolve({ proc: p, ip: m[1] }); }
    });
    p.on("exit", c => { clearTimeout(to); reject(new Error("az ál-streamer kilépett: " + c)); });
  });
}

// A régi felület rögzített portlistával (ENGINE_PORTS) csatlakozik. Más port esetén (helyi próba a saját porton)
// egy másolat kell, amely csak ezt a portot próbálja; a <base> miatt a mellette lévő fájlokat ugyanúgy betölti.
function pageUrl() {
  const src = path.join(repo, "gui_integrated_system.html");
  if (port === "47810") return "file://" + src + "?ui=4";
  let html = fs.readFileSync(src, "utf8");
  const before = html;
  html = html.replace(/const ENGINE_PORTS = \[[^\]]*\];/, `const ENGINE_PORTS = [${Number(port)}];`);
  if (html === before) throw new Error("az ENGINE_PORTS sor nem található");
  html = html.replace(/<head([^>]*)>/i, `<head$1><base href="file://${repo}/">`);
  const dst = path.join(process.env.AQ_WORK || require("os").tmpdir(), `gui_streamers_${port}.html`);
  fs.writeFileSync(dst, html);
  return "file://" + dst + "?ui=4";
}

const rows = page => page.$$eval("#streamersList li", lis => lis.map(li => ({
  name: li.querySelector(".streamers-name")?.textContent || "",
  maker: li.querySelector(".streamers-maker")?.textContent || "",
  addr: li.querySelector(".streamers-addr")?.textContent || "",
  labels: [...li.querySelectorAll(".streamers-labels span")].map(s => s.textContent),
  markup: li.querySelectorAll("b").length
})));

(async () => {
  const fake = await startFake();
  const browser = await chromium.launch();
  try {
    const page = await browser.newPage({ viewport: { width: 1600, height: 1000 } });
    const errors = [];
    page.on("pageerror", e => errors.push(e.message));
    await page.addInitScript(() => { try { localStorage.setItem("aqulify_lang", "hu"); } catch (e) {} });
    await page.goto(pageUrl());
    await page.waitForFunction(() => typeof aoCaps !== "undefined" && aoCaps === true, null, { timeout: 15000 });

    console.log("Hálózati lejátszók a Hangkimenet fülön");
    await page.click("#btnSinkMenu");
    await page.click("#devTab-output");
    check(await page.isVisible("#streamersWrap"), "a „Hálózati lejátszók” blokk látszik");
    check(!(await page.isVisible("#streamersList")), "keresés előtt nincs lista");

    await page.click("#btnStreamersSearch");
    check(await page.isDisabled("#btnStreamersSearch"), "keresés közben a gomb tiltott");
    check(/Keresés folyamatban/.test(await page.innerText("#streamersStatus")), "állapot: „Keresés folyamatban…”");
    await page.waitForFunction(() => !streamersState.loading, null, { timeout: 20000 });
    const r = await rows(page);
    console.log("  sorok: " + JSON.stringify(r));
    const mine = r.filter(x => x.addr.split(", ").includes(fake.ip));
    check(mine.length === 2, `az ál-streamer címén két sor (a motor saját vevője kimarad): ${mine.length}`);
    const a = mine.find(x => x.name.startsWith("Teszt nappali"));
    const b = mine.find(x => x.name.startsWith("Teszt konyha"));
    check(a && a.name === "Teszt nappali <b>x</b>" && a.markup === 0, "az eszköz neve szövegként jelenik meg, nem jelölésként");
    check(a && a.maker === "Teszt Gyarto · TS-1", "gyártó és modell: " + (a && a.maker));
    check(a && JSON.stringify(a.labels) === JSON.stringify(["UPnP/DLNA", "OpenHome"]), "címkék: UPnP/DLNA és OpenHome");
    check(b && JSON.stringify(b.labels) === JSON.stringify(["UPnP/DLNA", "Gyártói protokoll – csak felismerés"]),
          "a gyártói protokoll általános címkét kap: " + (b && b.labels.join(" | ")));
    const listText = await page.innerText("#streamersList");
    check(!/ZonePlayer|zoneplayer|sonos|heos|denon/i.test(listText), "a listában nincs gyártói protokollnév");
    check(await page.isEnabled("#btnStreamersSearch") && (await page.innerText("#streamersStatus")) === "",
          "a keresés végén a gomb újra használható, az állapotsor üres");
    await page.locator("#streamersWrap").scrollIntoViewIfNeeded();
    await page.screenshot({ path: path.join(shots, "gui_streamers_hu.png") });

    await page.evaluate(() => setLanguage("en"));
    const en = await rows(page);
    const bEn = en.find(x => x.name.startsWith("Teszt konyha"));
    check(bEn && bEn.labels.includes("Vendor protocol – detection only"), "angolul az általános címke: " + (bEn && bEn.labels.join(" | ")));
    // textContent: az innerText a CSS-es nagybetűsítést is visszaadná
    const titleEn = await page.textContent('#streamersWrap [data-i18n="ao.streamers"]');
    check(titleEn === "Network players", "angolul a blokk címe: " + titleEn);
    await page.screenshot({ path: path.join(shots, "gui_streamers_en.png") });
    await page.evaluate(() => setLanguage("hu"));

    console.log("Üres eredmény (az ál-streamer leállítva)");
    fake.proc.kill("SIGTERM");
    await new Promise(res => fake.proc.once("exit", res));
    await page.click("#btnStreamersSearch");
    await page.waitForFunction(() => !streamersState.loading, null, { timeout: 20000 });
    const r2 = await rows(page);
    check(!r2.some(x => x.addr.split(", ").includes(fake.ip)), "az ál-streamer nélkül nincs sor a címén");
    if (r2.length === 0)
      check(/Nem található hálózati lejátszó/.test(await page.innerText("#streamersStatus")), "üres lista: „Nem található hálózati lejátszó.”");

    check(errors.length === 0, "nincs JavaScript-hiba" + (errors.length ? ": " + errors.join(" | ") : ""));
  } finally {
    await browser.close();
    try { fake.proc.kill("SIGTERM"); } catch (e) {}
  }
  console.log(fails ? `${fails} HIBA` : "SIKERES");
  process.exit(fails ? 1 : 0);
})().catch(e => { console.error(e); process.exit(1); });
