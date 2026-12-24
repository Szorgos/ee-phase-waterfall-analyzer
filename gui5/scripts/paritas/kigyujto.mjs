#!/usr/bin/env node
/**
 * Paritás-kigyűjtő a FUTÓ felületről (asztali újradizájn, G0; paritas-szabaly 3/2).
 *
 * Ablak nélküli Chrome-ot indít saját, ideiglenes profillal, és a DevTools-protokollon vezérli a Node 22 beépített
 * WebSocketjével (külső csomag nincs). Nézetenként és panelhelyenként (jobbra / balra / alul) felveszi a látható és
 * elérhető vezérlőket (szerep, név, engedélyezett-e, műveletek), majd minden megnyomható elemet egyszer megnyom, és
 * felveszi, ami ettől megjelenik (lenyíló rész, menü, párbeszédablak, helyi menü), több szint mélyen.
 *
 * Biztonság: a lap a motornak csak olvasó üzenetet küldhet (a többit a kigyűjtő a lapon eldobja, de a típusát és a
 * mezőit feljegyzi), ezért a bejárás a motor állapotát nem írja át, és ugyanarról a forrásról mindig ugyanazt adja.
 * A lapot minden nézet előtt (és ha egy megnyomás után nem áll vissza) üres tárolóval újratölti.
 *
 * Kimenet a `--ki` mappába: `vezerlok.txt` (rendezett, összevethető), `uzenetek-elo.txt` (a megnyomásokra kiment
 * üzenettípusok és mezők), `osszesites.txt` (darabszámok), `nem-latott-testid.txt` (a forrásban megvan, futás közben
 * nem jelent meg), `naplo.txt`; `--kepek` esetén a `kepek/` mappa és az összesítő lapok.
 *
 * Amit NEM fed le: a natív ablak saját vezérlői (a böngészőben nincs natív híd), a legördülő listák más értékénél
 * megjelenő részek (a listák tartalmát felveszi, de nem állítja át), a motor visszaigazolására váró részek, és a
 * hardvertől függő állapotok (valódi DAC, mikrofon, Bluetooth).
 *
 * Használat (elszigetelt motor mellett, lásd elo.sh):
 *   node kigyujto.mjs --url <index.html címe ?ws_port=…-tal> --ws-port <port> --ki <mappa> --forras "<megnevezés>"
 *        [--zene <mappa>] [--nezet sound,cover] [--testids <testids.json>] [--kepek] [--csak-kepek]
 *        [--kep-nezet cover]   (a képekből csak ez a nézet, 1440 px-en, a panel jobbra)
 *        [--kep-js <fájl>]     (a képek és a mérés előtt a lapon lefuttatott előkészítő kód)
 *        [--profilok <fájl>]   (kitalált profilok a képekhez: profil-dokumentum JSON-ban, az elszigetelt motor kapja meg)
 *        alnézetek a --kep-nezet és a --keret listájában: measure, measure-analysis, compare (kitalált méréssel), sound-eq (ötsávos görbe; --kep-iras igen kell hozzá)
 *        [--keret sound,cover,library,tools,settings] (a --csak-kepek mellett: a közös keret őrzése – rések, sarkok, közös élek; keret.txt, lelet esetén hibával zár)
 *        [--meres cover,sound] (a --csak-kepek mellett; több nézet vesszővel; ismeretlen nézetnél az egész lap: levágott felirat és vízszintes túlcsordulás, meres.txt)
 *        [--kep-lang en]       (a képek és a mérés nyelve; alap: hu)
 *        [--kep-meret 1180x820] (a --kep-nezet képeinek mérete; alap: 1440x900)
 *        [--kep-iras igen] (csak a --csak-kepek mellett: a set_* üzenetek eljutnak az elszigetelt motorhoz)
 *        [--kep-temak studio-dark,obsidian-light] (a képek témái; alap: studio-dark,studio-light)
 *        [--melyseg 5]         (hány megnyomás mélyen járja be a megnyíló részeket; alap: 4)
 *        [--max <megnyomás egységenként>] [--chrome <program>] [--profil <mappa>]
 */
import { spawn } from "node:child_process";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";

const arg = (n, d = null) => {
  const i = process.argv.indexOf(`--${n}`);
  return i > 0 ? process.argv[i + 1] : d;
};
const flag = (n) => process.argv.includes(`--${n}`);

const URL0 = arg("url");
const WS_PORT = Number(arg("ws-port"));
const KI = arg("ki");
const FORRAS = arg("forras", "(nincs megadva)");
const ZENE = arg("zene");
const CSAK = arg("nezet") ? arg("nezet").split(",") : null;
/** A képek és a mérés előtt a lapon lefuttatott előkészítő kód (fájlból), pl. egy összecsukott rész kinyitása. */
const KEP_JS = arg("kep-js") ? fs.readFileSync(arg("kep-js"), "utf8") : null;
/** Kitalált profilok a képekhez: a profil-dokumentum JSON-fájlja; az elszigetelt motor a lap betöltése előtt kapja meg. */
const PROFILOK = arg("profilok") ? fs.readFileSync(arg("profilok"), "utf8") : null;
const KEP_LANG = arg("kep-lang") ?? "hu";
/** Csak a --csak-kepek módban: a `set_*` üzenetek eljutnak a motorhoz (a bejárás mindig csak olvas). */
const KEP_IRAS = arg("kep-iras") === "igen" && process.argv.includes("--csak-kepek");
const KEP_MERET = (arg("kep-meret") ?? "1440x900").split("x").map(Number);
const MAX = Number(arg("max", "1200"));
const MAX_MELYSEG = Number(arg("melyseg", "4"));
/** Biztonsági időkorlát egységenként (a megnyomások korlátja az elsődleges, mert az nem függ a gép terhelésétől). */
const IDO_MS = Number(arg("ido-perc", "45")) * 60000;
const CHROME = arg("chrome", process.env.CHROME || "google-chrome");
/** Nézetenként a külön is bejárandó kattintási utak (azonosítók sorrendben). */
const KEZDO_UTAK = {
  tools: ["meas-view-excess_common", "meas-view-phase", "meas-group-time"].map((v) => ["btn-tool-room", "btn-meas-page-analysis", v]),
};
const NEZETEK = ["sound", "cover", "library", "tools", "settings"];
const HELYEK = ["end", "start", "bottom"];

if (!URL0 || !KI || !Number.isInteger(WS_PORT)) {
  console.error("Használat: node kigyujto.mjs --url <cím> --ws-port <port> --ki <mappa> [--forras …] (lásd a fájl elejét)");
  process.exit(2);
}
if (WS_PORT === 47810 || WS_PORT === 47820) {
  console.error("A 47810-es és a 47820-as port a telepített motoré: a kigyűjtő oda nem kapcsolódik.");
  process.exit(2);
}
fs.mkdirSync(KI, { recursive: true });
const naploFajl = path.join(KI, "naplo.txt");
fs.writeFileSync(naploFajl, "");
const naplo = (s) => {
  fs.appendFileSync(naploFajl, `${s}\n`);
  console.log(s);
};
const var_ = (ms) => new Promise((r) => setTimeout(r, ms));

// ------------------------------------------------------------------ a lapon futó kód

/** Minden dokumentum elején lefut: üres tároló a megadott kezdőértékekkel, üzenetszűrő, és a gyűjtő függvények. */
function oldalKod(seed, sorszam, irhat) {
  try {
    localStorage.clear();
    for (const k of Object.keys(seed)) localStorage.setItem(k, seed[k]);
  } catch (_e) {
    /* a file:// összesítő lapon nincs tároló */
  }
  const P = (window.__aqP = { sends: [], els: [], sorszam });
  const FONAV = /^tab-(sound|library|cover|tools|settings)$/;
  // Csak olvasó üzenet mehet a motornak; a többit feljegyezzük és eldobjuk
  const OLVASO = /^(hello$|targets$|get_|subscribe$|library_(info|browse|albums|album|folder|art)$|queue_get$|playlist_(list|get)$)/;
  const eredeti = WebSocket.prototype.send;
  WebSocket.prototype.send = function (d) {
    let t = "(binaris)";
    let f = [];
    if (typeof d === "string") {
      try {
        const m = JSON.parse(d);
        t = String(m.type);
        f = Object.keys(m)
          .filter((k) => k !== "type")
          .sort();
      } catch (_e) {
        t = "(szoveg)";
      }
    }
    P.sends.push(`${t}\t${f.join(",")}`);
    // --kep-iras: a képekhez az elszigetelt motor beállítást is kaphat (pl. több sávos EQ-görbe); bejárásnál soha
    // Szűrőfájl (bináris keret) csak akkor megy át, ha a kép előkészítője külön kéri (window.__aqSzuroMehet): így
    // készülhet kép betöltött Convolver-szűrőről az elszigetelt, néma motoron
    const szuro = irhat && t === "(binaris)" && window.__aqSzuroMehet === true;
    if (!OLVASO.test(t) && !(irhat && /^set_/.test(t)) && !szuro) return undefined;
    return eredeti.call(this, d);
  };
  window.open = () => {
    P.sends.push("(window.open)\t");
    return null;
  };

  const VEZERLO = new Set(["switch", "menuitem", "menuitemradio", "menuitemcheckbox", "tab", "slider", "radio", "checkbox", "option", "combobox", "spinbutton", "link", "button", "treeitem", "separator", "searchbox", "textbox"]);
  const TAROLO = new Set(["dialog", "alertdialog", "menu", "listbox", "tooltip", "status", "alert"]);
  const szoveg = (s) => (s || "").replace(/\s+/g, " ").trim();
  const props = (el) => {
    for (const k in el) if (k.startsWith("__reactProps$")) return el[k] || null;
    return null;
  };
  const lathato = (el) => {
    if (el.closest('[aria-hidden="true"],[inert]')) return false;
    if (typeof el.checkVisibility === "function" && !el.checkVisibility({ visibilityProperty: true })) return false;
    return el.getClientRects().length > 0;
  };
  const nevOf = (el, szerep) => {
    let s = el.getAttribute("aria-label");
    if (!s) {
      const lb = el.getAttribute("aria-labelledby");
      if (lb) s = lb.split(/\s+/).map((id) => (document.getElementById(id) || {}).textContent || "").join(" ");
    }
    if (!szoveg(s) && el.labels && el.labels.length) s = el.labels[0].textContent;
    const tag = el.tagName;
    if (!szoveg(s) && (tag === "INPUT" || tag === "SELECT" || tag === "TEXTAREA")) {
      s = el.getAttribute("placeholder") || el.getAttribute("title") || (el.closest("label") || {}).textContent || "";
    } else if (!szoveg(s) && szerep !== "elem" && !TAROLO.has(szerep)) s = el.textContent;
    if (!szoveg(s)) s = el.getAttribute("title") || "";
    return szoveg(s).slice(0, 80);
  };

  P.gyujt = () => {
    P.els = [];
    const ki = [];
    const hozzaad = (el, o) => {
      o.idx = P.els.length;
      P.els.push(el);
      ki.push(o);
    };
    for (const el of document.body.querySelectorAll("*")) {
      const tag = el.tagName.toLowerCase();
      if (tag === "option" || tag === "script" || tag === "style" || tag === "path" || tag === "svg") continue;
      const role = el.getAttribute("role");
      const tid = el.getAttribute("data-testid");
      const type = tag === "input" ? el.getAttribute("type") || "text" : null;
      if (type === "hidden") continue;
      const p = props(el);
      let szerep = null;
      if (tag === "button" || tag === "summary" || tag === "select" || tag === "textarea") szerep = role && VEZERLO.has(role) ? role : tag;
      else if (tag === "input") szerep = role && VEZERLO.has(role) ? role : `input[${type}]`;
      else if (tag === "a" && el.hasAttribute("href")) szerep = "link";
      else if (role && VEZERLO.has(role)) szerep = role === "separator" && !el.hasAttribute("tabindex") ? null : role;
      else if (role && TAROLO.has(role)) szerep = role;
      const muv = [];
      if (szerep !== null && !TAROLO.has(szerep)) muv.push("katt");
      if (p && typeof p.onContextMenu === "function") muv.push("jobbkatt");
      if (p && typeof p.onDoubleClick === "function") muv.push("dupla");
      if (el.getAttribute("draggable") === "true" || (p && typeof p.onDragStart === "function")) muv.push("huz");
      if (szerep === null) {
        const katt = p && typeof p.onClick === "function";
        if (katt && (tid || el.hasAttribute("tabindex") || getComputedStyle(el).cursor === "pointer")) {
          szerep = "kattinthato";
          muv.unshift("katt");
        } else if (muv.length) szerep = "kattinthato";
        else if (tid) szerep = "elem";
        else continue;
      }
      if (!lathato(el)) continue;
      // Gépfüggő: a „két telepítés van a gépen” sáv csak ott jelenik meg, ahol a rendszerben is van Aqulify.
      // A listába nem kerül (a testid-jeit a statikus összevetés védi).
      if (el.closest('[data-testid="banner-dual-install"]')) continue;
      const sw = el.getAttribute("data-dsp-switch");
      const azon = tid || (sw ? `dsp-switch:${sw}` : "-");
      // Gépfüggő és magánadat: a szerveroldali mappatallózó listája a gép mappaneveit mutatja. A lista elemei
      // (testid nélküli gombok a zenei mappák ablakának görgethető, csak gombokból álló listájában) név helyett
      // egyetlen általános „MAPPA” sorként kerülnek a listába és az útba.
      const lst = el.parentElement;
      const mappa =
        tag === "button" &&
        !tid &&
        el.closest('[data-testid="dialog-library-roots"]') !== null &&
        lst !== null &&
        /(^|\s)overflow-y-auto(\s|$)/.test(lst.className || "") &&
        Array.from(lst.children).every((c) => c.tagName === "BUTTON" && !c.hasAttribute("data-testid"));
      const nev = mappa ? "MAPPA" : nevOf(el, szerep);
      const tiltva = el.disabled === true || el.getAttribute("aria-disabled") === "true" || el.closest("fieldset[disabled]") !== null;
      const szulo = el.parentElement ? el.parentElement.closest("[data-testid]") : null;
      hozzaad(el, {
        szerep,
        azon,
        nev,
        all: tiltva ? "tiltva" : "eng",
        muv: muv.join(",") || "-",
        szulo: szulo ? szulo.getAttribute("data-testid") : "",
        fonav: tid !== null && FONAV.test(tid),
        mappa,
      });
      if (tag === "select") {
        for (const o of el.options) {
          hozzaad(o, {
            szerep: "option",
            azon: tid ? `${tid}›${o.value}` : "-",
            nev: tid ? szoveg(o.textContent).slice(0, 80) : `${nev} › ${szoveg(o.textContent)}`.slice(0, 80),
            all: tiltva || o.disabled ? "tiltva" : "eng",
            muv: "-",
            szulo: tid || "",
            fonav: false,
          });
        }
      }
    }
    return ki;
  };

  P.tesz = (idx, mod) => {
    const el = P.els[idx];
    if (!el || !el.isConnected) return false;
    el.scrollIntoView({ block: "center", inline: "center" });
    const r = el.getBoundingClientRect();
    const o = { bubbles: true, cancelable: true, clientX: r.left + r.width / 2, clientY: r.top + r.height / 2, button: mod === "jobb" ? 2 : 0 };
    if (mod === "jobb") el.dispatchEvent(new MouseEvent("contextmenu", o));
    else if (mod === "dupla") el.dispatchEvent(new MouseEvent("dblclick", o));
    else if (typeof el.click === "function") el.click();
    else el.dispatchEvent(new MouseEvent("click", o)); // SVG-elemnek nincs click() metódusa
    return true;
  };

  P.kornyezet = () => {
    const h = document.documentElement;
    const tab = Array.from(document.querySelectorAll('[data-testid^="tab-"][aria-selected="true"]')).find((t) => FONAV.test(t.getAttribute("data-testid")));
    return [h.getAttribute("data-dock"), h.getAttribute("lang"), h.getAttribute("data-theme"), h.getAttribute("data-layout"), tab ? tab.getAttribute("data-testid") : "?", location.pathname].join("|");
  };
}

// ------------------------------------------------------------------ DevTools-kapcsolat

class Cdp {
  constructor(url) {
    this.ws = new WebSocket(url);
    this.id = 0;
    this.varo = new Map();
    this.figyelo = new Map();
    this.kesz = new Promise((res, rej) => {
      this.ws.addEventListener("open", () => res());
      this.ws.addEventListener("error", () => rej(new Error("DevTools-kapcsolat: hiba")));
    });
    this.ws.addEventListener("message", (ev) => {
      const m = JSON.parse(typeof ev.data === "string" ? ev.data : Buffer.from(ev.data).toString("utf8"));
      if (m.id && this.varo.has(m.id)) {
        const { res, rej } = this.varo.get(m.id);
        this.varo.delete(m.id);
        if (m.error) rej(new Error(`${m.error.message}`));
        else res(m.result);
      } else if (m.method && this.figyelo.has(m.method)) this.figyelo.get(m.method)(m.params);
    });
  }
  send(method, params = {}) {
    const id = ++this.id;
    return new Promise((res, rej) => {
      this.varo.set(id, { res, rej });
      this.ws.send(JSON.stringify({ id, method, params }));
      setTimeout(() => {
        if (this.varo.delete(id)) rej(new Error(`${method}: nem jött válasz 30 mp alatt`));
      }, 30000);
    });
  }
  on(method, fn) {
    this.figyelo.set(method, fn);
  }
}

let cdp;
let chrome;
let initScriptId = null;
let betoltesSzam = 0;

async function ev(expr) {
  const r = await cdp.send("Runtime.evaluate", { expression: expr, returnByValue: true, awaitPromise: true });
  if (r.exceptionDetails) throw new Error(`Lap-hiba: ${r.exceptionDetails.exception?.description ?? r.exceptionDetails.text}`);
  return r.result.value;
}

async function varj(expr, ms, mit) {
  const vege = Date.now() + ms;
  while (Date.now() < vege) {
    try {
      if (await ev(expr)) return true;
    } catch (_e) {
      /* betöltés közben a lap még nem válaszol */
    }
    await var_(150);
  }
  throw new Error(`Időtúllépés: ${mit}`);
}

async function chromeIndit() {
  const profil = arg("profil") || fs.mkdtempSync(path.join(os.tmpdir(), "aqpar-chrome-"));
  fs.mkdirSync(profil, { recursive: true });
  chrome = spawn(
    CHROME,
    [
      "--headless=new",
      "--remote-debugging-port=0",
      `--user-data-dir=${profil}`,
      "--mute-audio",
      "--no-first-run",
      "--no-default-browser-check",
      "--no-sandbox",
      "--disable-extensions",
      "--disable-background-networking",
      "--disable-component-update",
      "--disable-sync",
      "--disable-gpu",
      "--use-angle=swiftshader",
      "--enable-unsafe-swiftshader",
      "--hide-scrollbars",
      "--force-device-scale-factor=1",
      "--window-size=1440,900",
      "--lang=hu",
      "about:blank",
    ],
    { stdio: ["ignore", "ignore", fs.openSync(path.join(KI, "chrome.log"), "w")] },
  );
  const portFajl = path.join(profil, "DevToolsActivePort");
  const vege = Date.now() + 20000;
  while (!fs.existsSync(portFajl)) {
    if (Date.now() > vege) throw new Error("A Chrome nem indult el (nincs DevToolsActivePort).");
    await var_(150);
  }
  await var_(300);
  const port = Number(fs.readFileSync(portFajl, "utf8").split("\n")[0]);
  const lista = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
  const lap = lista.find((t) => t.type === "page");
  if (!lap) throw new Error("A Chrome-ban nincs lap.");
  cdp = new Cdp(lap.webSocketDebuggerUrl);
  await cdp.kesz;
  await cdp.send("Page.enable");
  await cdp.send("Runtime.enable");
  cdp.on("Page.javascriptDialogOpening", () => void cdp.send("Page.handleJavaScriptDialog", { accept: false }).catch(() => {}));
  await cdp.send("Page.setInterceptFileChooserDialog", { enabled: true }).catch(() => {});
  await cdp.send("Page.setDownloadBehavior", { behavior: "deny" }).catch(() => {});
  const v = await cdp.send("Browser.getVersion").catch(() => ({ product: "?" }));
  return v.product;
}

async function meret(w, h) {
  await cdp.send("Emulation.setDeviceMetricsOverride", { width: w, height: h, deviceScaleFactor: 1, mobile: false });
}

/** A felület betöltése üres tárolóval, a megadott nézetben, panelhellyel és témával. */
async function betolt(nezet, hely, tema = "studio-dark") {
  const seed = {
    aqulify_lang: KEP_LANG,
    aqulify_whatsnew_seen: "99.0.0",
    aqulify_theme: tema,
    aqulify_inspector_dock: hely === "-" ? "end" : hely,
  };
  if (initScriptId) await cdp.send("Page.removeScriptToEvaluateOnNewDocument", { identifier: initScriptId });
  const sorszam = ++betoltesSzam;
  initScriptId = (await cdp.send("Page.addScriptToEvaluateOnNewDocument", { source: `(${oldalKod.toString()})(${JSON.stringify(seed)}, ${sorszam}, ${KEP_IRAS});` })).identifier;
  await cdp.send("Page.navigate", { url: URL0 });
  // A sorszám igazolja, hogy már az új dokumentum válaszol, nem az előző
  await varj(
    `Boolean(window.__aqUi5Mounted) && Boolean(window.__aqP) && window.__aqP.sorszam === ${sorszam} && /\\d+\\.\\d+/.test((document.querySelector('[data-testid="engine-version-text"]') || {}).textContent || "")`,
    20000,
    "a felület nem indult el, vagy nem csatlakozott a motorhoz",
  );
  const kijelolve = `Boolean(document.querySelector('[data-testid="tab-${nezet}"][aria-selected="true"]'))`;
  if (!(await ev(kijelolve))) {
    await ev(`document.querySelector('[data-testid="tab-${nezet}"]').click()`);
    await varj(kijelolve, 5000, `a(z) ${nezet} nézet nem nyílt meg`);
  }
  await var_(700);
}

// ------------------------------------------------------------------ bejárás

const kulcsoz = (lista) => {
  const n = new Map();
  for (const e of lista) {
    const k = `${e.szerep}|${e.azon}|${e.nev}`;
    const i = n.get(k) ?? 0;
    n.set(k, i + 1);
    e.kulcs = i ? `${k}#${i}` : k;
  }
  return lista;
};
const gyujt = async () => kulcsoz(await ev("__aqP.gyujt()"));
/** Két egymás utáni azonos gyűjtésig vár (animáció, késleltetett megjelenés). */
async function gyujtStabil() {
  let elozo = await gyujt();
  for (let i = 0; i < 4; i++) {
    await var_(180);
    const most = await gyujt();
    if (most.length === elozo.length) return most;
    elozo = most;
  }
  return elozo;
}
/** A múló jelzések (értesítés, buborék) és a testid-es tartalomelemek nem részei az állapot ujjlenyomatának. */
const ALLAPOTBA_NEM = new Set(["status", "alert", "tooltip", "elem"]);
const jelOf = async (lista) => `${await ev("__aqP.kornyezet()")}\n${lista.filter((e) => !ALLAPOTBA_NEM.has(e.szerep)).map((e) => e.kulcs).join("\n")}`;

const NEM_NYOMHATO = /^(select|textarea|option|link|slider|spinbutton|searchbox|textbox|input\[(?!checkbox\]|radio\]))/;
const nyomhato = (e) => e.muv.split(",").includes("katt") && e.all === "eng" && !NEM_NYOMHATO.test(e.szerep) && !e.fonav;
const modok = (e) => [
  ...(nyomhato(e) ? ["katt"] : []),
  ...(e.muv.includes("jobbkatt") ? ["jobb"] : []),
  ...(e.muv.includes("dupla") ? ["dupla"] : []),
];
const szamNelkul = (s) => s.replace(/\d+/g, "N");
const fajta = (e) => (e.azon !== "-" ? szamNelkul(e.azon) : `${e.szerep}|${szamNelkul(e.nev)}|${e.szulo}`);
const rovidNev = (e, mod) => `${e.azon !== "-" ? e.azon : `${e.szerep} „${e.nev.slice(0, 40)}”`}${mod === "katt" ? "" : mod === "jobb" ? " (jobb gomb)" : " (dupla)"}`;

const uzenetek = new Set();
const latottAzon = new Set();

async function bejar(nezet, hely) {
  const elemek = new Map(); // azonosság → { szerep, azon, nev, eng, muv:Set, db, ut }
  const megnyomva = new Set();
  let nyomas = 0;
  let csonka = false;
  let ujratoltes = 0;

  const rogzit = (lista, ut) => {
    const db = new Map();
    for (const e of lista) {
      // A motor által generált hosszú azonosító (pl. lejátszási lista) futásonként más lehet: a listában „ID”
      // (ugyanígy a bejárás közben mentett célgörbe időbélyeges azonosítója a lenyíló lista értékében)
      const azon = e.azon.replace(/[0-9a-f]{12,}/g, "ID").replace(/›t(?=[a-z]*\d)[a-z0-9]{11,}$/, "›ID");
      const id = `${e.szerep}\t${azon !== "-" ? `#${azon}` : e.nev}`;
      // a mappák száma gépfüggő: a „MAPPA” sor darabszáma mindig 1
      db.set(id, e.mappa ? 1 : (db.get(id) ?? 0) + 1);
      if (azon !== "-") latottAzon.add(azon);
      let r = elemek.get(id);
      if (!r) {
        r = { szerep: e.szerep, azon, nev: e.nev, eng: false, muv: new Set(), db: 0, ut };
        elemek.set(id, r);
      }
      if (e.all === "eng") r.eng = true;
      for (const m of e.muv === "-" ? [] : e.muv.split(",")) r.muv.add(m);
    }
    for (const [id, n] of db) {
      const r = elemek.get(id);
      if (n > r.db) r.db = n;
    }
  };
  const uzenetGyujt = async () => {
    for (const s of await ev("__aqP.sends.splice(0)")) uzenetek.add(s);
  };
  const lep = async (kulcs, mod) => {
    const most = await gyujt();
    const c = most.find((x) => x.kulcs === kulcs);
    if (!c) return false;
    try {
      await ev(`__aqP.tesz(${c.idx}, ${JSON.stringify(mod)})`);
    } catch (e) {
      // Egy elem hibája nem állíthatja meg az egész nézet bejárását
      naplo(`  [figyelem] ${nezet}/${hely}: a megnyomás hibát dobott (${kulcs}): ${String(e.message).split("\n")[0]}`);
    }
    await var_(300);
    return true;
  };
  const escape = async () => {
    for (const type of ["keyDown", "keyUp"]) {
      await cdp.send("Input.dispatchKeyEvent", { type, key: "Escape", code: "Escape", windowsVirtualKeyCode: 27, nativeVirtualKeyCode: 27 });
    }
    await var_(250);
  };
  /** Vissza az `ut` szerinti állapotba: előbb Escape, ha az nem elég, újratöltés és az út újrajátszása. */
  const visszaallit = async (ut, celJel) => {
    if ((await jelOf(await gyujt())) === celJel) return;
    for (let i = 0; i < 2; i++) {
      await escape();
      if ((await jelOf(await gyujt())) === celJel) return;
    }
    ujratoltes++;
    await uzenetGyujt();
    await betolt(nezet, hely);
    for (const l of ut) {
      if (!(await lep(l.kulcs, l.mod))) {
        naplo(`  [figyelem] ${nezet}/${hely}: újrajátszáskor nincs meg: ${l.kulcs}`);
        break;
      }
    }
    await gyujtStabil();
  };

  // Az első szint (a nézet minden megnyomható eleme) előbb teljesen végigmegy; a mélyebb szintek utána jönnek,
  // hogy a megnyomások korlátja soha ne az első szintet csonkítsa.
  const halasztott = [];
  const felfedez = async (ut, jeloltek, alap, celJel, melyseg) => {
    for (const j of jeloltek) {
      for (const mod of modok(j)) {
        const f = `${mod}|${fajta(j)}`;
        if (megnyomva.has(f)) continue;
        if (nyomas >= MAX || Date.now() - kezdet > IDO_MS) {
          csonka = true;
          return;
        }
        megnyomva.add(f);
        if (!(await lep(j.kulcs, mod))) {
          await visszaallit(ut, celJel);
          if (!(await lep(j.kulcs, mod))) {
            naplo(`  [figyelem] ${nezet}/${hely}: nem található megnyomáshoz: ${j.kulcs}`);
            continue;
          }
        }
        nyomas++;
        const utana = await gyujtStabil();
        await uzenetGyujt();
        const ujUt = [...ut, { kulcs: j.kulcs, mod, nev: rovidNev(j, mod) }];
        const kornyOk = (await ev("__aqP.kornyezet()")) === celJel.split("\n")[0];
        if (kornyOk) {
          rogzit(utana, `nyit: ${ujUt.map((x) => x.nev).join(" › ")}`);
          const ujak = utana.filter((x) => !alap.has(x.kulcs) && modok(x).length > 0);
          if (ujak.length && melyseg < MAX_MELYSEG) {
            const kov = { ut: ujUt, ujak, alap: new Set(utana.map((x) => x.kulcs)), jel: await jelOf(utana) };
            if (melyseg === 1) halasztott.push(kov);
            else await felfedez(kov.ut, kov.ujak, kov.alap, kov.jel, melyseg + 1);
          }
        }
        await visszaallit(ut, celJel);
        if (csonka) return;
      }
    }
  };

  const kezdet = Date.now();
  await betolt(nezet, hely);
  const gyoker = await gyujtStabil();
  await uzenetGyujt();
  rogzit(gyoker, "alap");
  const tenylegesHely = await ev('document.documentElement.getAttribute("data-dock")');
  const vanPanel = await ev('document.getElementById("e2-inspector-pane") !== null');
  const gyokerJel = await jelOf(gyoker);
  await felfedez([], gyoker.filter((x) => modok(x).length > 0), new Set(gyoker.map((x) => x.kulcs)), gyokerJel, 1);
  for (const h of halasztott) {
    if (csonka) break;
    await visszaallit([], gyokerJel);
    if (!(await lep(h.ut[0].kulcs, h.ut[0].mod))) continue;
    await gyujtStabil();
    await felfedez(h.ut, h.ujak, h.alap, h.jel, 2);
  }
  // Kimondott kezdőutak: a többoldalas nézetek aloldalait a véletlen bejárási sorrend nem feltétlenül éri el
  // (egy vezérlőt csak egyszer nyom meg), ezért ezeket a saját útjukon is bejárja.
  for (const ut of KEZDO_UTAK[nezet] ?? []) {
    if (csonka) break;
    await betolt(nezet, hely);
    const lepesek = [];
    let most = await gyujtStabil();
    for (const azon of ut) {
      const e = most.find((x) => x.azon === azon);
      if (!e || !(await lep(e.kulcs, "katt"))) {
        naplo(`  [figyelem] ${nezet}/${hely}: a kezdőút eleme nincs meg: ${azon}`);
        break;
      }
      nyomas++;
      lepesek.push({ kulcs: e.kulcs, mod: "katt", nev: azon });
      most = await gyujtStabil();
      await uzenetGyujt();
      rogzit(most, `nyit: ${lepesek.map((x) => x.nev).join(" › ")}`);
    }
    if (lepesek.length !== ut.length) continue;
    const alapGyoker = new Set(gyoker.map((x) => x.kulcs));
    const jeloltek = most.filter((x) => !alapGyoker.has(x.kulcs) && modok(x).length > 0);
    await felfedez(lepesek, jeloltek, new Set(most.map((x) => x.kulcs)), await jelOf(most), 2);
  }
  await uzenetGyujt();
  return { elemek, nyomas, csonka, ujratoltes, tenylegesHely, vanPanel };
}

// ------------------------------------------------------------------ motor előkészítése (kitalált mintaadat)

async function motorElokeszit() {
  const info = { verzio: "?", caps: 0, zene: "nincs" };
  const ws = new WebSocket(`ws://127.0.0.1:${WS_PORT}`);
  const kapott = [];
  await new Promise((res, rej) => {
    ws.addEventListener("open", res);
    ws.addEventListener("error", () => rej(new Error(`A motor nem érhető el a(z) ${WS_PORT} porton.`)));
  });
  ws.addEventListener("message", (e) => {
    if (typeof e.data !== "string") return;
    try {
      kapott.push(JSON.parse(e.data));
    } catch (_e) {
      /* nem JSON */
    }
  });
  const kuld = (m) => ws.send(JSON.stringify(m));
  const var1 = async (pred, ms) => {
    const vege = Date.now() + ms;
    while (Date.now() < vege) {
      const m = kapott.find(pred);
      if (m) return m;
      await var_(100);
    }
    return null;
  };
  kuld({ type: "hello", client: "gui5", app_version: "paritas", platform: "desktop" });
  kuld({ type: "get_state" });
  const st = await var1((m) => Array.isArray(m.caps) || m.type === "state", 6000);
  if (st) {
    info.verzio = String(st.version ?? st.engine ?? "a felület fejléce szerint");
    info.caps = Array.isArray(st.caps) ? st.caps.length : 0;
  }
  if (PROFILOK) {
    // Ugyanaz az üzenet, amivel a felület ment (`save_presets`); a lap az induló állapottal kapja vissza
    const doc = JSON.parse(PROFILOK);
    kuld({ type: "save_presets", data: JSON.stringify(doc) });
    await var_(600);
    info.profilok = `${Object.keys(doc.presets ?? {}).length} kitalált profil`;
  }
  if (ZENE) {
    kuld({ type: "library_set_roots", roots: [ZENE] });
    // A bejárás végéig várunk: a `library` válasz `scanning` mezője hamis, és van felvett szám
    let lib = null;
    for (let i = 0; i < 40 && !lib; i++) {
      await var_(500);
      kapott.length = 0;
      kuld({ type: "library_info" });
      lib = await var1((m) => m.type === "library" && !m.scanning && Number(m.tracks) > 0, 600);
    }
    kapott.length = 0;
    kuld({ type: "library_albums", offset: 0, limit: 20 });
    const al = await var1((m) => m.type === "library_albums" && Array.isArray(m.items), 5000);
    const id = al?.items?.[0]?.id;
    if (lib && id !== undefined) {
      kuld({ type: "queue_play", source: "album", id: String(id) });
      await var_(1500);
      kuld({ type: "media", action: "pause" });
      await var_(600);
      info.zene = `${lib.tracks} szám, ${al.items.length} album, az első album a sorban (szüneteltetve)`;
    } else if (lib) {
      // Címke nélküli fájlokból nem lesz album: ilyenkor az első mappa kerül a sorba
      kapott.length = 0;
      kuld({ type: "library_folder", id: "" });
      const gy = await var1((m) => m.type === "library_folder" && Array.isArray(m.folders), 5000);
      let mappa = gy?.folders?.[0]?.id;
      if (mappa !== undefined) {
        kapott.length = 0;
        kuld({ type: "library_folder", id: String(mappa) });
        const al2 = await var1((m) => m.type === "library_folder" && Array.isArray(m.folders), 5000);
        if (al2?.folders?.[0]?.id !== undefined && !(al2.tracks ?? []).length) mappa = al2.folders[0].id;
        kuld({ type: "queue_play", source: "folder", id: String(mappa) });
        await var_(1500);
        kuld({ type: "media", action: "pause" });
        await var_(600);
        info.zene = `${lib.tracks} szám, album nincs (címke nélküli fájlok), az első mappa a sorban (szüneteltetve)`;
      } else info.zene = `${lib.tracks} szám, de sem album, sem mappa nem kérdezhető le`;
    } else info.zene = "a zenetár üres maradt (a motor nem vette fel a mintafájlokat)";
  }
  naplo(`Motor: verzió ${info.verzio}, ${info.caps} képesség; mintaadat: ${info.zene}${info.profilok ? `, ${info.profilok}` : ""}; üzenettípusok: ${[...new Set(kapott.map((m) => m.type))].join(", ")}`);
  ws.close();
  return info;
}

// ------------------------------------------------------------------ képek

const NEZET_NEV = { cover: "Most szól", sound: "Hangzás", library: "Zenetár", tools: "Eszközök", settings: "Beállítások" };

// Alnézetek a képekhez és a keret-őrhöz: egy fő nézetből nyílnak, kitalált adattal előkészítve.
const sajat = (f) => fs.readFileSync(new URL(f, import.meta.url), "utf8");
const KATT = (id) => `(async () => { for (let i = 0; i < 50; i++) { const b = document.querySelector('[data-testid="${id}"]'); if (b) { b.click(); await new Promise((r) => setTimeout(r, 900)); return "ok"; } await new Promise((r) => setTimeout(r, 100)); } return "nincs ${id}"; })()`;
const ALNEZETEK = {
  measure: { alap: "tools", lepesek: () => [sajat("./keret-meres.js")] },
  "measure-analysis": { alap: "tools", lepesek: () => [sajat("./keret-meres.js"), KATT("btn-meas-page-analysis")] },
  compare: { alap: "tools", lepesek: () => [KATT("btn-tool-compare")] },
  "sound-eq": { alap: "sound", lepesek: () => [sajat("./keret-hangzas.js")] },
  // P12: a többi modul színpada (a modul gombja a láncban; a gomb felirata a modul neve)
  ...Object.fromEntries(
    [["sound-conv", "convolver"], ["sound-limiter", "limiter"], ["sound-bass", "bass"], ["sound-mono", "mono"]].map(([n, modul]) => [
      n,
      { alap: "sound", lepesek: () => [`(async () => { for (let i = 0; i < 50; i++) { const b = document.getElementById("dsp-name-${modul}"); if (b) { if (b.getAttribute("aria-expanded") !== "true") b.click(); await new Promise((r) => setTimeout(r, 900)); return "ok"; } await new Promise((r) => setTimeout(r, 100)); } return "nincs modulgomb: ${modul}"; })()`] },
    ])
  ),
};
async function betoltNezet(nezet, hely, tema) {
  const a = ALNEZETEK[nezet];
  await betolt(a ? a.alap : nezet, hely, tema);
  if (!a) return;
  await ev(`for (const id of ["btn-dual-dismiss", "btn-er-consent-no"]) { const b = document.querySelector('[data-testid="' + id + '"]'); if (b) b.click(); }`);
  for (const kod of a.lepesek()) {
    const v = await ev(kod);
    if (!/^ok/.test(String(v))) throw new Error(`alnézet (${nezet}): ${v}`);
  }
}
const HELY_NEV = { end: "panel jobbra", start: "panel balra", bottom: "panel alul" };

const KEP_TEMAK = (arg("kep-temak") ?? "studio-dark,studio-light").split(",");
async function kepek() {
  const dir = path.join(KI, "kepek");
  fs.mkdirSync(dir, { recursive: true });
  // --kep-nezet cover: csak az a nézet, 1440 px-en, a panel jobbra (egy lépés előtte-utána képeihez), összesítő nélkül
  const szuk = arg("kep-nezet");
  for (const nezet of szuk ? szuk.split(",") : ["cover", "sound"]) {
    const cellak = [];
    for (const [w, h] of szuk ? [KEP_MERET] : [[1440, 900], [1180, 820]]) {
      for (const tema of KEP_TEMAK) {
        for (const hely of szuk ? ["end"] : HELYEK) {
          await meret(w, h);
          await betoltNezet(nezet, hely, tema);
          // A gépfüggő és az első indításkor megjelenő sávokat elrejtjük, hogy a kép a nézetet mutassa
          await ev(`for (const id of ["btn-dual-dismiss", "btn-er-consent-no"]) { const b = document.querySelector('[data-testid="' + id + '"]'); if (b) b.click(); }`);
          if (KEP_JS) await ev(KEP_JS);
          await var_(900);
          const nev = `mai-${nezet}-${w}-${tema.endsWith("light") ? "vilagos" : "sotet"}-${hely}.png`;
          const { data } = await cdp.send("Page.captureScreenshot", { format: "png" });
          fs.writeFileSync(path.join(dir, nev), Buffer.from(data, "base64"));
          cellak.push({ nev, felirat: `${NEZET_NEV[nezet]} – ${w} px – ${tema.endsWith("light") ? "világos" : "sötét"} – ${HELY_NEV[hely]}` });
          naplo(`  kép: ${nev}`);
        }
      }
    }
    if (szuk) continue;
    const html = `<!DOCTYPE html><html lang="hu"><head><meta charset="UTF-8"><title>Mai felület – ${NEZET_NEV[nezet]}</title>
<style>body{margin:16px;background:#f4f4f2;color:#1c1917;font:14px/1.4 system-ui,sans-serif}h1{font-size:18px;margin:0 0 4px}p{margin:0 0 12px}
.racs{display:grid;grid-template-columns:repeat(3,720px);gap:14px}figure{margin:0}img{width:720px;display:block;border:1px solid #a8a29e}figcaption{padding:4px 0 0}</style></head>
<body><h1>Mai felület (${FORRAS}) – ${NEZET_NEV[nezet]}</h1><p>Összevetéshez: 1440 és 1180 px, sötét és világos (Stúdió), a panel jobbra, balra és alul. Kitalált mintaadat.</p>
<div class="racs">${cellak.map((c) => `<figure><img src="${c.nev}" alt="${c.felirat}"><figcaption>${c.felirat}</figcaption></figure>`).join("")}</div></body></html>\n`;
    const lap = path.join(dir, `osszesito-${nezet}.html`);
    fs.writeFileSync(lap, html);
    await meret(2220, 1200);
    await cdp.send("Page.navigate", { url: `file://${lap}` });
    await varj('document.readyState === "complete" && Array.from(document.images).every((i) => i.complete)', 15000, "az összesítő lap nem töltött be");
    const m = await cdp.send("Page.getLayoutMetrics");
    const s = m.cssContentSize ?? m.contentSize;
    const { data } = await cdp.send("Page.captureScreenshot", {
      format: "png",
      captureBeyondViewport: true,
      clip: { x: 0, y: 0, width: Math.ceil(s.width), height: Math.ceil(s.height), scale: 1 },
    });
    fs.writeFileSync(path.join(dir, `osszesito-${nezet}.png`), Buffer.from(data, "base64"));
    naplo(`  összesítő: osszesito-${nezet}.png`);
  }
  await meret(1440, 900);
}

// ------------------------------------------------------------------ túlcsordulás-mérés

/** A lapon fut: levágott felirat és vízszintes túlcsordulás a megadott gyökerek alatt (számszerűen, kép nélkül). */
function tulcsordulasKod(gyokerek) {
  const ki = [];
  const de = document.documentElement;
  if (de.scrollWidth > de.clientWidth + 1) ki.push(`lap: vízszintes túlcsordulás (${de.scrollWidth} > ${de.clientWidth})`);
  const nev = (el) => el.getAttribute("data-testid") || `${el.tagName.toLowerCase()}.${String(el.className?.baseVal ?? el.className).split(" ")[0]}`;
  for (const sel of gyokerek) {
    let gy = document.querySelector(sel);
    if (!gy) {
      ki.push(`nincs meg: ${sel}`);
      continue;
    }
    if (sel.includes("player-play")) gy = gy.closest("footer, [class*='player']") ?? gy.parentElement;
    const gr = gy.getBoundingClientRect();
    for (const el of [gy, ...gy.querySelectorAll("*")]) {
      if (el.closest('[aria-hidden="true"]') && !el.closest("button")) continue;
      const cs = getComputedStyle(el);
      if (cs.display === "none" || cs.visibility === "hidden") continue;
      const r = el.getBoundingClientRect();
      if (!r.width || !r.height) continue;
      if (el.scrollWidth > el.clientWidth + 1 && cs.overflowX !== "visible" && el.clientWidth > 0)
        ki.push(`${sel} › ${nev(el)}: vízszintesen levág vagy görget (${el.scrollWidth} > ${el.clientWidth}) „${(el.textContent ?? "").trim().slice(0, 40)}”`);
      if (r.right > gr.right + 1 || r.left < gr.left - 1)
        ki.push(`${sel} › ${nev(el)}: kilóg a tárolóból (${Math.round(r.left)}–${Math.round(r.right)}, a tároló ${Math.round(gr.left)}–${Math.round(gr.right)})`);
      if (r.right > innerWidth + 1) ki.push(`${sel} › ${nev(el)}: kilóg az ablakból (${Math.round(r.right)} > ${innerWidth})`);
      // függőleges betűlevágás: levágó dobozban a szöveg betűmagassága (a sor tartalmi doboza) kilóg a dobozból
      if (cs.overflowY !== "visible") {
        for (const n of el.childNodes) {
          if (n.nodeType !== 3 || !n.textContent.trim()) continue;
          const rg = document.createRange();
          rg.selectNodeContents(n);
          const t = rg.getBoundingClientRect();
          const lent = t.bottom - r.bottom;
          const fent = r.top - t.top;
          if (lent > 0.5 || fent > 0.5)
            ki.push(`${sel} › ${nev(el)}: a betűk alja/teteje levágódhat (lent ${lent.toFixed(1)} px, fent ${fent.toFixed(1)} px; sormagasság ${cs.lineHeight}, betű ${cs.fontSize}) „${n.textContent.trim().slice(0, 30)}”`);
        }
      }
    }
  }
  // felirat nélküli gombok leltára (ikon-gomb): nem hiba, a döntéshez kell
  const ikonok = new Set();
  for (const b of document.querySelectorAll("button, [role=button]")) {
    const r = b.getBoundingClientRect();
    if (!r.width || !r.height || getComputedStyle(b).visibility === "hidden") continue;
    if ((b.textContent ?? "").trim()) continue;
    ikonok.add(b.getAttribute("data-testid") || b.getAttribute("aria-label") || b.getAttribute("title") || "névtelen");
  }
  if (ikonok.size) ki.push(`megjegyzés: felirat nélküli gomb (${ikonok.size}): ${[...ikonok].sort().join(", ")}`);
  // függőleges görgetés a színpad két részén: nem hiba, de látszódjon
  for (const id of ["cover-card", "cover-quick-card"]) {
    const el = document.querySelector(`[data-testid="${id}"]`);
    if (el && el.scrollHeight > el.clientHeight + 1) ki.push(`megjegyzés: ${id} függőlegesen görgethető (${el.scrollHeight} > ${el.clientHeight})`);
  }
  const b = document.querySelector('[data-testid="cover-artwork"]')?.getBoundingClientRect();
  if (b) ki.push(`adat: borító ${Math.round(b.width)}×${Math.round(b.height)}, cím: „${(document.querySelector('[data-testid="np-title"]')?.textContent ?? "").slice(0, 30)}…”`);
  const fej = document.querySelector('[data-testid="eq-header-controls"]')?.getBoundingClientRect();
  if (fej) ki.push(`adat: EQ-fejléc ${Math.round(fej.width)}×${Math.round(fej.height)} px, láncsorok: ${document.querySelectorAll("[data-dsp-row]").length}, Preamp-mező: ${document.querySelectorAll('[data-testid="input-preamp"]').length} db`);
  return ki;
}

const MERES_GYOKEREK = {
  cover: ['[data-testid="now-playing-stage"]', '[data-testid="queue-panel"]', '[data-testid="player-play"]'],
  sound: ['[data-testid="eq-header-controls"]', ".e2-sound-insp", '[data-testid="player-play"]'],
};

/** --meres <nézet>: 1440 és 1180 px, mindhárom panelhely; a --kep-js megadásával a lap előkészíthető (pl. kinyitott sáv). */
async function meres(nezetek) {
  const sorok = [];
  for (const nezet of nezetek.split(","))
  for (const [w, h] of [[1440, 900], [1180, 820]]) {
    for (const hely of HELYEK) {
      for (const allapot of KEP_JS ? ["alap", "kep-js után"] : ["alap"]) {
        await meret(w, h);
        await betolt(nezet, hely, "studio-dark");
        await ev(`for (const id of ["btn-dual-dismiss", "btn-er-consent-no"]) { const b = document.querySelector('[data-testid="' + id + '"]'); if (b) b.click(); }`);
        if (allapot !== "alap") await ev(KEP_JS);
        await var_(900);
        const lelet = await ev(`(${tulcsordulasKod.toString()})(${JSON.stringify(MERES_GYOKEREK[nezet] ?? ["body"])})`);
        for (const l of lelet) sorok.push(`${nezet}\t${w} px\t${hely}\t${allapot}\t${l}`);
      }
    }
  }
  fs.writeFileSync(path.join(KI, "meres.txt"), `# forrás: ${FORRAS}\n${sorok.join("\n")}\n`);
  naplo(`  mérés: meres.txt (${sorok.filter((s) => !/\t(adat|megjegyzés): /.test(s)).length} lelet)`);
  await meret(1440, 900);
}

// ------------------------------------------------------------------ keret-őr (K1)

/**
 * A lapon fut: a közös keret szabályai (K1, az A terv szerint). Felület = háttérrel rendelkező, legalább 160×40 px-es,
 * legkülső elem (a beágyazottakat nem nézi). Két szomszédos felület közt a rés 12 px (± 1), a sarkuk azonos, és
 * szögletes felület nem fut neki lekerekítettnek. Az ablak teljes szélességét kitöltő sáv (felső sáv, lejátszósáv)
 * szögletes maradhat, de a rés ott is 12 px. A színpad oszlopa és az oldalsó panel fent és lent egy magasságban áll.
 */
function keretKod() {
  const ki = [];
  const RES = 12;
  const vw = innerWidth;
  const vh = innerHeight;
  const alfa = (c) => {
    if (!c || c === "transparent") return 0;
    const m = c.match(/rgba?\(([^)]+)\)/);
    if (!m) return 1;
    const p = m[1].split(/[,/ ]+/).filter(Boolean);
    return p.length >= 4 ? parseFloat(p[3]) : 1;
  };
  const nev = (el) => el.getAttribute("data-testid") || `${el.tagName.toLowerCase()}.${String(el.className?.baseVal ?? el.className).split(" ").filter(Boolean).slice(0, 2).join(".")}`;
  const shell = document.querySelector(".e2-shell");
  if (!shell) return ["nincs meg: .e2-shell"];
  const fel = [];
  const jar = (el, vago) => {
    for (const ch of el.children) {
      const cs = getComputedStyle(ch);
      if (cs.display === "none" || cs.visibility === "hidden" || ch.classList.contains("e2-atmo")) continue;
      // a felső sáv és a lejátszósáv az ablak teljes szélességű sávja: egy felület, a belsejét nem nézzük
      if (ch.classList.contains("e2-topbar") || ch.classList.contains("e2-playerbar")) {
        const s = ch.getBoundingClientRect();
        fel.push({ nev: nev(ch), r: s, w: s.width, h: s.height, sarok: 0, sav: true });
        continue;
      }
      let r = ch.getBoundingClientRect();
      let v = vago;
      if (cs.display !== "contents") {
        if (!r.width || !r.height) continue;
        // csak a látható rész számít (görgető doboz levágja)
        r = { left: Math.max(r.left, v.left), right: Math.min(r.right, v.right), top: Math.max(r.top, v.top), bottom: Math.min(r.bottom, v.bottom) };
        if (r.right - r.left < 1 || r.bottom - r.top < 1) continue;
        const w = r.right - r.left;
        const h = r.bottom - r.top;
        const hatter = alfa(cs.backgroundColor) > 0.5 || cs.backgroundImage !== "none";
        if (hatter && w >= 160 && h >= 40 && w * h < vw * vh * 0.9) {
          fel.push({ nev: nev(ch), r, w, h, sarok: parseFloat(cs.borderTopLeftRadius) || 0, sav: r.left <= 0.5 && r.right >= vw - 0.5 });
          continue;
        }
        if (cs.overflowX !== "visible" || cs.overflowY !== "visible") v = r;
      }
      jar(ch, v);
    }
  };
  jar(shell, { left: 0, right: vw, top: 0, bottom: vh });
  const fed = (a1, a2, b1, b2) => Math.min(a2, b2) - Math.max(a1, b1);
  const gorgeto = (() => {
    const st = document.querySelector(".e2-stage");
    return st ? st.offsetWidth - st.clientWidth : 0;
  })();
  for (let i = 0; i < fel.length; i++) {
    const a = fel[i];
    for (let j = i + 1; j < fel.length; j++) {
      const b = fel[j];
      const fugg = fed(a.r.top, a.r.bottom, b.r.top, b.r.bottom);
      const viz = fed(a.r.left, a.r.right, b.r.left, b.r.right);
      let res = null;
      let irany = "";
      if (fugg >= 24 && viz <= 1) {
        res = Math.max(a.r.left, b.r.left) - Math.min(a.r.right, b.r.right);
        irany = "egymás mellett";
      } else if (viz >= 24 && fugg <= 1) {
        res = Math.max(a.r.top, b.r.top) - Math.min(a.r.bottom, b.r.bottom);
        irany = "egymás alatt";
      } else if (fugg > 1 && viz > 1) {
        ki.push(`${a.nev} és ${b.nev}: két felület fedi egymást (${Math.round(viz)}×${Math.round(fugg)} px)`);
        continue;
      }
      if (res === null || res >= 40) continue;
      if (Math.abs(res - RES) > 1) ki.push(`${a.nev} és ${b.nev} (${irany}): a rés ${res.toFixed(1)} px, nem ${RES}`);
      if (!a.sav && !b.sav && Math.abs(a.sarok - b.sarok) > 0.5) ki.push(`${a.nev} és ${b.nev} (${irany}): eltérő sarok (${a.sarok} és ${b.sarok} px)`);
      if ((a.sarok === 0) !== (b.sarok === 0) && res < RES - 1) ki.push(`${a.nev} és ${b.nev} (${irany}): szögletes felület fut neki lekerekítettnek (rés ${res.toFixed(1)} px)`);
    }
  }
  // az ablak széle: a bal szélső és a jobb szélső kártya 12 px-re áll tőle (görgetősáv mellett annyival beljebb)
  const kartya = fel.filter((x) => !x.sav);
  if (kartya.length) {
    const bal = kartya.reduce((m, x) => (x.r.left < m.r.left ? x : m));
    const jobb = kartya.reduce((m, x) => (x.r.right > m.r.right ? x : m));
    // a középre zárt, keskeny tartalom (Eszközök, Beállítások) két oldalt egyforma távolságra áll: az nem a keret hibája
    const kozepen = Math.abs(bal.r.left - (vw - jobb.r.right)) <= 1 + gorgeto && bal.r.left > RES + 1;
    if (kozepen) ki.push(`megjegyzés: a tartalom középre zárt, a két szélén ${bal.r.left.toFixed(0)} px`);
    else if (Math.abs(bal.r.left - RES) > 1) ki.push(`${bal.nev}: az ablak bal szélétől ${bal.r.left.toFixed(1)} px, nem ${RES}`);
    const j = vw - jobb.r.right;
    if (!kozepen && Math.abs(j - RES) > 1 && Math.abs(j - RES - gorgeto) > 1) ki.push(`${jobb.nev}: az ablak jobb szélétől ${j.toFixed(1)} px, nem ${RES}`);
  }
  const oszlop = document.querySelector(".e2-stage-col")?.getBoundingClientRect();
  const panel = document.querySelector(".e2-inspector");
  // a nézet kérésére becsukott panel (Mérés: Eredmény, Szobarajz) nem látszik: nincs mit a színpadhoz mérni
  const csukva = panel && getComputedStyle(panel).display === "none";
  if (csukva) ki.push("megjegyzés: az oldalsó panel csukva van (a nézet kérésére), a színpad teljes szélességű");
  if (oszlop && panel && !csukva && getComputedStyle(panel).position !== "absolute" && document.documentElement.getAttribute("data-dock") !== "bottom") {
    const p = panel.getBoundingClientRect();
    if (Math.abs(p.top - oszlop.top) > 1) ki.push(`a színpad és az oldalsó panel nem egy magasságban kezdődik (${oszlop.top.toFixed(1)} és ${p.top.toFixed(1)} px)`);
    if (Math.abs(p.bottom - oszlop.bottom) > 1) ki.push(`a színpad és az oldalsó panel nem egy magasságban végződik (${oszlop.bottom.toFixed(1)} és ${p.bottom.toFixed(1)} px)`);
    const kartyak = fel.filter((x) => x.r.left >= p.left - 1 && x.r.right <= p.right + 1 && x.r.top >= p.top - 1);
    if (kartyak.length && Math.abs(Math.min(...kartyak.map((x) => x.r.top)) - p.top) > 1) ki.push("az oldalsó panel első kártyája nem a panel tetején kezdődik");
    if (kartyak.length && Math.abs(Math.max(...kartyak.map((x) => x.r.bottom)) - p.bottom) > 1) ki.push("az oldalsó panel utolsó kártyája nem a panel aljáig ér");
  }
  // P12: a Hangzás állapotsora a kártya alján teljes egészében látszik (a kártya levágó doboz: ami kilóg, eltűnik)
  const allapot = document.querySelector('[data-testid="sound-status-row"]');
  if (allapot && allapot.getBoundingClientRect().height > 0) {
    const kartya = allapot.closest(".aq-sound-stage-card, .aq-card") ?? allapot.parentElement;
    const kr = kartya.getBoundingClientRect();
    const ar = allapot.getBoundingClientRect();
    const belso = kr.bottom - (parseFloat(getComputedStyle(kartya).borderBottomWidth) || 0);
    if (ar.bottom > belso + 0.5) ki.push(`állapotsor: az alja ${(ar.bottom - belso).toFixed(1)} px-lel a kártya alja alá lóg (levágódik)`);
    if (allapot.scrollHeight > allapot.clientHeight + 1) ki.push(`állapotsor: a tartalma magasabb a sornál (${allapot.scrollHeight} > ${allapot.clientHeight} px)`);
    let sorDb = 0;
    for (const c of allapot.querySelectorAll(".aq-sound-status-cell")) {
      const r = c.getBoundingClientRect();
      if (r.bottom > Math.min(belso, ar.bottom) + 0.5) ki.push(`állapotsor: „${(c.textContent ?? "").trim().slice(0, 40)}” alja kilóg (${r.bottom.toFixed(1)} > ${Math.min(belso, ar.bottom).toFixed(1)} px)`);
      if (r.top > ar.top + r.height * 0.6) sorDb = 2;
    }
    // a sor nem lehet átlátszó, ha alá görgethet a tartalom (különben a grafikon átütne rajta)
    if (kartya.scrollHeight > kartya.clientHeight + 1 && /rgba\(.*,\s*0\)|transparent/.test(getComputedStyle(allapot).backgroundColor)) ki.push("állapotsor: a kártya görget, de a sor háttere átlátszó");
    if (kartya.scrollHeight > kartya.clientHeight + 1) ki.push(`megjegyzés: a színpad kártyája függőlegesen görget (${kartya.scrollHeight} > ${kartya.clientHeight} px), az állapotsor alul rögzítve látszik`);
    ki.push(`megjegyzés: állapotsor ${Math.round(ar.width)}×${Math.round(ar.height)} px, ${sorDb === 2 ? "két sorban" : "egy sorban"}, ${allapot.querySelectorAll(".aq-sound-status-cell").length} rész, ablak ${innerWidth} px`);
  }
  ki.push(`adat: ${fel.length} felület: ${fel.map((x) => `${x.nev} ${Math.round(x.w)}×${Math.round(x.h)} r${x.sarok}`).join("; ")}`);
  return ki;
}

/** --keret <nézetek>: 1440×900, mindhárom panelhely, sötét és világos téma; lelet esetén a futás hibával zár. */
async function keret(nezetek) {
  const sorok = [];
  for (const nezet of nezetek.split(","))
    for (const hely of HELYEK) {
      for (const tema of ["studio-dark", "studio-light"]) {
        await meret(1440, 900);
        await betoltNezet(nezet, hely, tema);
        await ev(`for (const id of ["btn-dual-dismiss", "btn-er-consent-no"]) { const b = document.querySelector('[data-testid="' + id + '"]'); if (b) b.click(); }`);
        if (KEP_JS) await ev(KEP_JS);
        await var_(900);
        const lelet = await ev(`(${keretKod.toString()})()`);
        for (const l of lelet) sorok.push(`${nezet}\t${hely}\t${tema}\t${l}`);
        // P12: a Hangzás állapotsora széles ablakban is (a többi vizsgálat mércéje 1440 px, az itt nem ismétlődik)
        if (nezet.startsWith("sound") && tema === "studio-light") {
          await meret(1920, 1080);
          await var_(700);
          const szeles = await ev(`(${keretKod.toString()})()`);
          for (const l of szeles.filter((x) => x.includes("állapotsor"))) sorok.push(`${nezet}\t${hely}\t${tema}\t${l.replace("állapotsor", "állapotsor (1920 px)")}`);
          await meret(1440, 900);
        }
      }
    }
  const hibas = sorok.filter((s) => !/\t(adat|megjegyzés): /.test(s));
  fs.writeFileSync(path.join(KI, "keret.txt"), `# forrás: ${FORRAS}\n${sorok.join("\n")}\n`);
  naplo(`  keret-őr: keret.txt (${hibas.length} lelet)`);
  await meret(1440, 900);
  if (hibas.length) throw new Error(`keret-őr: ${hibas.length} lelet (keret.txt)`);
}

// ------------------------------------------------------------------ fő

function kiir(egysegek, motor, bongeszo) {
  const sorok = [];
  const ossz = [];
  for (const [egys, r] of egysegek) {
    const [nezet, hely] = egys.split("/");
    let vez = 0;
    let tiltva = 0;
    let elem = 0;
    for (const e of r.elemek.values()) {
      sorok.push([nezet, hely, e.szerep, e.azon, e.nev.replace(/\t/g, " "), e.eng ? "eng" : "tiltva", [...e.muv].sort().join(",") || "-", e.db, e.ut].join("\t"));
      if (e.szerep === "elem" || ["dialog", "alertdialog", "menu", "listbox", "tooltip", "status", "alert", "option"].includes(e.szerep)) elem++;
      else {
        vez++;
        if (!e.eng) tiltva++;
      }
    }
    if (hely !== "-") sorok.push([nezet, hely, "panelhely", `data-dock=${r.tenylegesHely}`, `a kért hely: ${hely}`, "eng", "-", 1, "alap"].join("\t"));
    ossz.push(`${egys}\t${vez} vezérlő (ebből ${tiltva} letiltva)\t${elem} egyéb elem (lista-elem, ablak, menü, jelzés)\t${r.nyomas} megnyomás${r.csonka ? " – CSONKA (elérte a korlátot)" : ""}\t${r.ujratoltes} újratöltés`);
  }
  sorok.sort();
  const fej = [
    `# Paritás-vezérlőlista a futó felületről (gui5/scripts/paritas/kigyujto.mjs)`,
    `# forrás: ${FORRAS}`,
    `# motor: ${motor.verzio}, ${motor.caps} képesség; mintaadat: ${motor.zene}; böngésző: ${bongeszo}; ablak: 1440×900, magyar, Stúdió sötét`,
    `# egységek: ${[...egysegek.keys()].join(", ")}`,
    `# oszlopok: nézet\tpanelhely\tszerep\tazonosító\tnév\tállapot\tműveletek\tdarab\tút`,
  ];
  fs.writeFileSync(path.join(KI, "vezerlok.txt"), `${fej.join("\n")}\n${sorok.join("\n")}\n`);
  fs.writeFileSync(path.join(KI, "osszesites.txt"), `# forrás: ${FORRAS}\n${ossz.join("\n")}\n`);
  fs.writeFileSync(path.join(KI, "uzenetek-elo.txt"), `# forrás: ${FORRAS}\n# a megnyomásokra a lap által küldött (vagy küldeni próbált) üzenetek: típus\tmezők\n${[...uzenetek].sort().join("\n")}\n`);
  const tf = arg("testids");
  if (tf) {
    const ids = JSON.parse(fs.readFileSync(tf, "utf8")).testids;
    const latott = [...latottAzon].map((a) => a.split("›")[0]);
    const nem = ids.filter((id) => (id.endsWith("*") ? !latott.some((a) => a.startsWith(id.slice(0, -1))) : !latott.includes(id)));
    fs.writeFileSync(
      path.join(KI, "nem-latott-testid.txt"),
      `# forrás: ${FORRAS}\n# A forrásban szereplő, de a bejárás alatt meg nem jelent testid-ek (${nem.length} / ${ids.length}).\n# Ok lehet: állapotfüggő (mérés, hiba, eszköz), natív ablak, Pi-keret, vagy a bejárás nem érte el.\n${nem.join("\n")}\n`,
    );
  }
}

(async () => {
  const motor = await motorElokeszit();
  const bongeszo = await chromeIndit();
  naplo(`Böngésző: ${bongeszo}; forrás: ${FORRAS}`);
  await meret(1440, 900);
  const egysegek = new Map();
  let hiba = 0;
  if (!flag("csak-kepek")) {
    for (const nezet of NEZETEK) {
      if (CSAK && !CSAK.includes(nezet)) continue;
      let helyek = HELYEK;
      for (let i = 0; i < helyek.length; i++) {
        const t0 = Date.now();
        try {
          const r = await bejar(nezet, helyek[i]);
          // Panel nélküli nézetben a panelhely nem számít: egyszer járjuk be, „-” jelöléssel
          const hely = r.vanPanel ? helyek[i] : "-";
          egysegek.set(`${nezet}/${hely}`, r);
          naplo(`${nezet}/${hely}: ${r.elemek.size} elem, ${r.nyomas} megnyomás, ${r.ujratoltes} újratöltés, ${Math.round((Date.now() - t0) / 1000)} mp${r.csonka ? " – CSONKA" : ""}`);
          if (!r.vanPanel) helyek = [helyek[0]];
        } catch (e) {
          hiba++;
          naplo(`[HIBA] ${nezet}/${helyek[i]}: ${e.message}`);
        }
        kiir(egysegek, motor, bongeszo);
      }
    }
  }
  if (flag("kepek") || flag("csak-kepek")) {
    try {
      if (arg("keret")) await keret(arg("keret"));
      else if (arg("meres")) await meres(arg("meres"));
      else await kepek();
    } catch (e) {
      hiba++;
      naplo(`[HIBA] képek: ${e.message}`);
    }
  }
  chrome.kill();
  naplo(hiba ? `KÉSZ, ${hiba} hibával.` : "KÉSZ.");
  process.exit(hiba ? 1 : 0);
})().catch((e) => {
  naplo(`[VÉGZETES] ${e.stack ?? e.message}`);
  if (chrome) chrome.kill();
  process.exit(1);
});
