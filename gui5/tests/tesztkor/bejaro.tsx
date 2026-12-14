import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { vi } from "vitest";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import { usePlayerStore } from "@/store/playerStore";
import { useStreamerStore } from "@/store/streamerStore";
import { useSystemStore } from "@/store/systemStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { useToolsStore } from "@/store/toolsStore";
import { useTopbarStore } from "@/store/topbarStore";
import * as wsSession from "@/ws/session";

/**
 * A funkció-tesztkör közös bejárója (terv-teljes-tesztkor, 2.1 pont). Az S1 (Hang nézet) és az S3 (a többi nézet,
 * az ablakok és a sávok) ugyanezt használja.
 *
 * Egy terület egy renderelt részlet (nézet, ablak, menü). A bejáró minden vezérlőjét egyszer megnyomja, a WebSocket
 * helyén rögzítő áll, és három dolgot néz:
 *   1. a leltár szerinti üzenet megy-e ki, a vezérlő saját mezőjével, és a motor forrása (`include/ws_bridge.hpp`)
 *      ismeri-e a típust és a mezőket;
 *   2. a kapcsoló visszakapcsol-e, a választócsoportban pontosan egy aktív-e;
 *   3. a felirat vagy az aria-állapot a két állásban eltér-e.
 * Leltárzáró, két irányban: hiba, ha a területen olyan vezérlő van, amely nincs a leltárban, vagy a leltárban olyan
 * sor van, amely már nincs a területen. Halott gomb: megnyomás után sem üzenet, sem látható változás.
 */

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

export type Fajta = "kapcsolo" | "valaszto" | "ertek" | "lista" | "gomb" | "lenyito" | "kihagy";

export interface LeltarSor {
  fajta: Fajta;
  /** A kimenő üzenet típusa; null: helyi vezérlő (nem küld a motornak, de látható hatása van). */
  uzenet: string | null;
  /** Az üzenet mezője, amelyet ez a vezérlő állít (pontozott út is lehet, pl. "outputs.1.gain"). */
  mezo?: string;
  /** Gombnál és választónál: a `mezo` elvárt értéke. */
  ertek?: string | number | boolean;
  /** Ismert hiba azonosítója és leírása: az ellenőrzés fut, de az eredménye a külön `it.fails` esetben jelenik meg. */
  ismertHiba?: string;
  megj?: string;
  /** Csak a javaslatban: az első kiment üzenet, hogy a sort kézzel ki lehessen tölteni. A teszt nem olvassa. */
  pelda?: unknown;
}

export type Leltar = Record<string, Record<string, LeltarSor>>;

export interface Terulet {
  nev: string;
  /** Kiinduló állapot beállítása és a renderelendő elem; minden megnyomás előtt újra lefut. */
  felallit: () => ReactNode;
  /** A bejárás előtt sorban megnyomott vezérlők kulcsa (menü, ablak megnyitása). */
  nyit?: string[];
  /** A bejárt rész CSS-szelektora a dokumentumban (alapértelmezés: az egész). */
  belul?: string;
  /** Csak az erre illő kulcsok (a többit másik terület járja be). */
  csak?: RegExp;
  /** Ezekre illő kulcsok kimaradnak (más teszt fedi őket; a megjegyzés a leltárfájl mellett áll). */
  kiveve?: RegExp;
  /** A bekérő ablak szövegmezőibe sorban beírt értékek a gombok megnyomása előtt (név, szám, cím). */
  elotolt?: string | string[];
  /** Ennyi ms-mal tovább jár a hamis óra a megnyitás után (pl. késleltetve megjelenő sáv). */
  ido?: number;
}

export const TESZTKOR_DIR = path.resolve(process.cwd(), "tests/tesztkor");
export const JAVASLAT = process.env.AQ_TESZTKOR_LELTAR === "javaslat";

export function leltarBetolt(fajl: string): Leltar {
  const f = path.join(TESZTKOR_DIR, fajl);
  return fs.existsSync(f) ? (JSON.parse(fs.readFileSync(f, "utf8")) as Leltar) : {};
}

// ------------------------------------------------------------------ a motor forrása (a protokoll igazsága)

/**
 * A motor üzenetkezelői: a híd (`ws_bridge.hpp`), valamint a zenetár, a sor, a lejátszási listák
 * (`library_bridge.hpp`) és a rádió (`radio_bridge.hpp`) kezelője, amelyeket a híd a típus szerint hív.
 */
const ENGINE_SRC = [
  "include/ws_bridge.hpp",
  "include/library_bridge.hpp",
  "include/radio_bridge.hpp",
  // Egyes üzeneteket a híd a platform motorjának ad tovább (pl. restore_choice, restore_mode): ott olvassák a mezőket
  "src/pipewire_plugin.cpp",
  "windows/engine/aether_engine.cpp",
  "macos/engine/mac_engine.mm",
]
  .map((f) => fs.readFileSync(path.resolve(process.cwd(), "..", f), "utf8"))
  .join("\n");
/** Az üzenetkezelő elejétől ennyi karakteren belül kell a mező olvasásának lennie. */
const ENGINE_ABLAK = 3500;
/**
 * Ezeknél a kezelő külön függvényt hív, és az olvassa a mezőket. Az első név hívásának ott kell lennie a kezelő
 * elején (így a táblázat nem avulhat el észrevétlenül); a mezőket a felsorolt függvények törzsében keressük.
 */
const ENGINE_FUGGVENY: Record<string, string[]> = {
  set_multiout: ["handleSetMultiOut"],
  set_way_eq: ["handleSetWayEq", "parseWayEq"],
  queue_play: ["messageItems"],
  queue_load: ["messageItems"],
  queue_add: ["messageItems"],
  target_pair: ["handleTargetPair"],
  pair_approve: ["handlePairApprove"],
};
/**
 * Egy üzenetcsalád közös mezője, amelyet a kezelő a típusválasztás előtt, egyszer olvas: a lejátszási listák
 * kezelője az `id`-t (`library_bridge.hpp`). A minta szó szerint megvan-e a forrásban: ha nem, a tábla elavult.
 */
const ENGINE_ELOOLVAS: ReadonlyArray<{ elotag: string; mezo: string; minta: string }> = [
  { elotag: "playlist_", mezo: "id", minta: 'const std::string id = str("id");' },
];
/** Minden DSP-üzenet közös mezői: a kezelőlánc előtt olvassa a motor. */
const ENGINE_KOZOS = ["val", "seq", "zone"];

export function engineProblems(type: string, fields: readonly string[]): string[] {
  const out: string[] = [];
  if (type === "(binaris)") {
    if (!ENGINE_SRC.includes("AEIR")) out.push("a motor forrásában nincs AEIR bináris keret");
    return out;
  }
  let windows: string[];
  const modMatch = /^set_module_(.+)$/.exec(type);
  if (modMatch) {
    const idx = ENGINE_SRC.indexOf('type.rfind("set_module_", 0)');
    if (idx < 0 || !ENGINE_SRC.slice(idx, idx + ENGINE_ABLAK).includes(`mod == "${modMatch[1]}"`)) {
      return [`${type}: a motor nem ismeri ezt a modult`];
    }
    windows = [ENGINE_SRC.slice(idx, idx + ENGINE_ABLAK)];
  } else {
    windows = [];
    const needle = `type == "${type}"`;
    for (let i = ENGINE_SRC.indexOf(needle); i >= 0; i = ENGINE_SRC.indexOf(needle, i + 1)) {
      windows.push(ENGINE_SRC.slice(i, i + ENGINE_ABLAK));
    }
    if (windows.length === 0) return [`${type}: a motor forrásában nincs ilyen üzenettípus`];
  }
  const fns = ENGINE_FUGGVENY[type] ?? [];
  if (fns[0] && !windows.some((w) => w.slice(0, 600).includes(`${fns[0]}(msg`))) {
    out.push(`${type}: a motor kezelője már nem hívja a ${fns[0]} függvényt (a teszt táblázata elavult)`);
  }
  for (const fn of fns) {
    const def = ENGINE_SRC.search(new RegExp(`\\b${fn}\\s*\\(const json::Value&`));
    if (def < 0) out.push(`${type}: a motor forrásában nincs ${fn} függvény`);
    else windows.push(ENGINE_SRC.slice(def, def + ENGINE_ABLAK));
  }
  for (const f of fields) {
    const lit = `"${f}"`;
    if (ENGINE_KOZOS.includes(f) ? ENGINE_SRC.includes(lit) : windows.some((w) => w.includes(lit))) continue;
    const elo = ENGINE_ELOOLVAS.find((e) => type.startsWith(e.elotag) && e.mezo === f);
    if (elo && ENGINE_SRC.includes(elo.minta)) continue;
    out.push(`${type}: a motor kezelője nem olvas "${f}" mezőt`);
  }
  return out;
}

// ------------------------------------------------------------------ DOM-segédek

const VEZERLO =
  "button, input, select, textarea, summary, [role=switch], [role=menuitem], [role=menuitemradio], [role=menuitemcheckbox], [role=tab], [role=slider], [role=radio], [role=checkbox], [role=option], a[href]";

export function ownText(el: Element): string {
  return (el.textContent ?? "").replace(/\s+/g, " ").trim();
}

function baseKey(el: Element): string {
  const tid = el.getAttribute("data-testid");
  if (tid) return tid;
  const sw = el.getAttribute("data-dsp-switch");
  if (sw) return `lanc-kapcsolo:${sw}`;
  const row = el.closest("[data-dsp-row]");
  if (row && el.tagName === "BUTTON") return `lanc-sor:${row.getAttribute("data-dsp-row")}`;
  const tag = el.tagName.toLowerCase();
  const type = el.getAttribute("type");
  if (tag === "input" && type === "range") {
    const sib = el.parentElement?.querySelector("input[data-testid]");
    if (sib) return `${sib.getAttribute("data-testid")}~csuszka`;
  }
  // Azonosító nélküli kapcsoló, jelölő, számmező, lista: a felirata az állapottól függhet, ezért a kulcs a
  // legközelebbi azonosított szülőből és a fajtából áll (pl. "mo-card-1>switch")
  const fajta = el.getAttribute("role") === "switch" ? "switch" : tag === "select" ? "select" : tag === "input" && (type === "checkbox" || type === "number") ? type : null;
  const szulo = fajta ? el.parentElement?.closest("[data-testid]:not([data-testid^=panel-])") : null;
  if (fajta && szulo) return `${szulo.getAttribute("data-testid")}>${fajta}`;
  const id = el.getAttribute("id");
  // A React és a Base UI generált azonosítója rajzolásonként más lehet, ezért nem kulcs
  if (id && !/^(:|«|_r_|base-ui-)/.test(id)) return `#${id}`;
  const name = el.getAttribute("aria-label") || ownText(el) || ownText(el.closest("label") ?? el);
  return `${tag}${type ? `[${type}]` : ""}:${name.slice(0, 40)}`;
}

export function controls(scope: ParentNode | null): Array<{ key: string; el: Element }> {
  const seen = new Map<string, number>();
  return Array.from(scope?.querySelectorAll(VEZERLO) ?? []).map((el) => {
    const k = baseKey(el);
    const n = seen.get(k) ?? 0;
    seen.set(k, n + 1);
    return { key: n ? `${k}#${n}` : k, el };
  });
}

export function stateOf(el: Element): string | null {
  if (el instanceof HTMLInputElement && (el.type === "checkbox" || el.type === "radio")) return String(el.checked);
  return el.getAttribute("aria-checked") ?? el.getAttribute("aria-pressed") ?? el.getAttribute("aria-selected");
}

export function setValue(el: HTMLInputElement | HTMLSelectElement | HTMLTextAreaElement, value: string): void {
  const proto =
    el instanceof HTMLSelectElement
      ? HTMLSelectElement.prototype
      : el instanceof HTMLTextAreaElement
        ? HTMLTextAreaElement.prototype
        : HTMLInputElement.prototype;
  const setter = Object.getOwnPropertyDescriptor(proto, "value")!.set!;
  act(() => {
    setter.call(el, value);
    el.dispatchEvent(new Event(el instanceof HTMLSelectElement ? "change" : "input", { bubbles: true }));
  });
  tick();
}

/** A késleltetett küldések lefuttatása (pl. EQ-sáv 40 ms, profil automatikus mentése 900 ms): hamis órával. */
export function tick(): void {
  act(() => {
    vi.advanceTimersByTime(1000);
  });
}

export function click(el: Element): void {
  act(() => (el as HTMLElement).click());
  tick();
}

/** Egy érték megváltoztatása, majd a mező elhagyása (blur), ahogy a felhasználó teszi; visszaadja az új értéket. */
export function changeValue(el: Element): string | number | null {
  const v = changeValueRaw(el);
  if (v !== null && el.isConnected) {
    act(() => void el.dispatchEvent(new FocusEvent("focusout", { bubbles: true })));
    tick();
  }
  return v;
}

/** Egy érték megváltoztatása; visszaadja az új értéket (szám, ha annak olvasható). */
function changeValueRaw(el: Element): string | number | null {
  if (el instanceof HTMLSelectElement) {
    const opts = Array.from(el.options).filter((o) => o.value !== el.value && !o.disabled);
    const opt = opts.find((o) => o.value !== "") ?? opts[0];
    if (!opt) return null;
    setValue(el, opt.value);
    return opt.value !== "" && Number.isFinite(Number(opt.value)) ? Number(opt.value) : opt.value;
  }
  if (el instanceof HTMLInputElement && (el.type === "range" || el.type === "number")) {
    const cur = Number(el.value);
    const step = Number(el.step) > 0 ? Number(el.step) : 1;
    const max = el.max === "" ? Infinity : Number(el.max);
    const next = Number((cur + step <= max ? cur + step : cur - step).toFixed(6));
    setValue(el, String(next));
    return next;
  }
  if (el instanceof HTMLInputElement && el.type === "url") {
    setValue(el, "https://tesztkor.example/stream");
    return "https://tesztkor.example/stream";
  }
  if (el instanceof HTMLInputElement || el instanceof HTMLTextAreaElement) {
    // Számjegyes szövegmező (pl. a párosító kód): betűt a mező helyesen eldob, ezért számot írunk
    const v = el.getAttribute("inputmode") === "numeric" ? "123456" : "Tesztkor";
    setValue(el, v);
    return v;
  }
  return null;
}

export function flat(obj: unknown, prefix = "", out: Record<string, unknown> = {}): Record<string, unknown> {
  if (obj !== null && typeof obj === "object") {
    for (const [k, v] of Object.entries(obj as Record<string, unknown>)) flat(v, prefix ? `${prefix}.${k}` : k, out);
  } else {
    out[prefix] = obj;
  }
  return out;
}

const same = (a: unknown, b: unknown) =>
  typeof a === "number" && typeof b === "number" ? Math.abs(a - b) < 1e-6 : a === b || Number(a) === Number(b);

// ------------------------------------------------------------------ rögzítő, felállítás

export type Msg = { type: string } & Record<string, unknown>;
/** A kiment üzenetek (a WebSocket helyén) és a látható mellékhatások száma (fájlválasztó, letöltés, új ablak). */
export const rogzito = { sent: [] as Msg[], sideEffects: 0 };
export const sent = rogzito.sent;

let container: HTMLDivElement | null = null;
let root: Root | null = null;

export function mount(t: Terulet): void {
  // Az előző rajzolás tárolóiban függő időzítők (pl. lista-frissítés) ne itt süljenek el
  vi.clearAllTimers();
  const node = t.felallit();
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  act(() => root!.render(<div>{node}</div>));
  for (const k of t.nyit ?? []) {
    const hit = controls(document.body).find((c) => c.key === k);
    if (!hit) throw new Error(`${t.nev}: a megnyitáshoz kellő vezérlő nincs meg: ${k}`);
    click(hit.el);
  }
  tick();
  if (t.ido) act(() => void vi.advanceTimersByTime(t.ido!));
  sent.length = 0;
  rogzito.sideEffects = 0;
}

export function unmount(): void {
  if (root) act(() => root!.unmount());
  container?.remove();
  root = null;
  container = null;
  document.body.innerHTML = "";
}

export function scopeOf(t: Terulet): ParentNode | null {
  return t.belul ? document.querySelector(t.belul) : document.body;
}

function teruletKulcsok(t: Terulet): string[] {
  return controls(scopeOf(t))
    .map((c) => c.key)
    .filter((k) => (!t.csak || t.csak.test(k)) && !(t.kiveve && t.kiveve.test(k)));
}

/** A bekérő ablak szövegmezőinek kitöltése (a bejárt vezérlőt kivéve), utána a rögzítő ürítése. */
function elotolt(t: Terulet, kiveve: Element): void {
  const vals = Array.isArray(t.elotolt) ? t.elotolt : [t.elotolt!];
  const mezok = Array.from(scopeOf(t)?.querySelectorAll<HTMLInputElement>("input:not([type=checkbox]):not([type=radio]):not([type=file]):not([type=range])") ?? []);
  mezok.forEach((m, i) => {
    if (m !== kiveve && vals[i] !== undefined) setValue(m, vals[i]!);
  });
  sent.length = 0;
}

export function listKeys(t: Terulet): string[] {
  mount(t);
  try {
    return teruletKulcsok(t);
  } finally {
    unmount();
  }
}

/** Bármi, amiből látszik, hogy a kattintásnak hatása volt: DOM, a tárolók, vagy rögzített mellékhatás. */
function fingerprint(): unknown[] {
  return [
    document.body.innerHTML,
    // A jelölő és a mező pillanatnyi értéke nem látszik az innerHTML-ben (tulajdonság, nem jellemző)
    Array.from(document.querySelectorAll<HTMLInputElement>("input, select, textarea"))
      .map((e) => `${e.checked}:${e.value}`)
      .join("|"),
    useDspStore.getState(),
    useSystemStore.getState(),
    usePlayerStore.getState(),
    useToolsStore.getState(),
    useAppStore.getState(),
    useStreamerStore.getState(),
    useTopbarStore.getState(),
    useInspectorDockStore.getState(),
    useTargetLibrary.getState(),
    localStorage.length ? JSON.stringify({ ...localStorage }) : "",
    rogzito.sideEffects,
  ];
}
const changed = (a: unknown[], b: unknown[]) => a.some((x, i) => x !== b[i]);

// ------------------------------------------------------------------ nyelv

export let I18N: Record<string, Record<string, string>> = {};
/** Állapotot kimondó feliratok: ilyen szöveg a két állásban nem maradhat ugyanaz. */
let ALLAPOTSZAVAK = new Set<string>();

function i18nBetolt(): void {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  window.AQ_I18N = I18N;
  ALLAPOTSZAVAK = new Set<string>();
  for (const lang of ["hu", "en"]) {
    for (const k of ["mod.btnOn", "mod.btnOff", "mod.on", "mod.off", "mo.outOn"]) {
      const s = I18N[lang]?.[k];
      if (s) ALLAPOTSZAVAK.add(s);
    }
  }
  for (const w of ["Be", "Ki", "BE", "KI", "On", "Off", "ON", "OFF"]) ALLAPOTSZAVAK.add(w);
}

/**
 * Egy magyar szöveges kulcs („button[button]:Mentés új profilként”) angol párja: a felirat magyar fordítási kulcsát
 * megkeresi, és az angol szövegre cseréli. Azonosítós kulcsot változatlanul hagy.
 */
export function kulcsNyelven(key: string, lang: string): string {
  if (lang === "hu") return key;
  const m = /^([a-z]+(?:\[[a-z]+\])?:)(.+?)(#\d+)?$/.exec(key);
  if (!m) return key;
  const hu = I18N.hu ?? {};
  const cel = I18N[lang] ?? {};
  const k = Object.keys(hu).find((x) => (hu[x] ?? "").slice(0, 40) === m[2] && cel[x]);
  return k ? `${m[1]}${cel[k]!.slice(0, 40)}${m[3] ?? ""}` : key;
}

/** A magyar ékezetes betűk (az angol felületen ilyen nem maradhat, kivéve a tesztadatot és a nyelvek saját nevét). */
const MAGYAR = /[áéíóöőúüűÁÉÍÓÖŐÚÜŰ]/;
const NYERS_KULCS = /^[a-z][A-Za-z0-9]*(?:\.[A-Za-z0-9_]+)+$/;

/**
 * A nem angol (magyar) szöveg és a nyers fordítási kulcs keresése a dokumentumban: a látható szöveg és a
 * `title`, `aria-label`, `placeholder` jellemző. Az `engedett` szövegek (tesztadat, nyelvnevek) kimaradnak.
 */
export function forditasHibak(scope: ParentNode, engedett: readonly string[]): string[] {
  const kulcsok = new Set([...Object.keys(I18N.hu ?? {}), ...Object.keys(I18N.en ?? {})]);
  const out = new Set<string>();
  const nez = (s: string, hol: string) => {
    const x = s.replace(/\s+/g, " ").trim();
    if (!x) return;
    let maradek = x;
    for (const e of engedett) maradek = maradek.split(e).join("");
    if (MAGYAR.test(maradek)) out.add(`${hol}: magyar szöveg: „${x.slice(0, 80)}”`);
    for (const szo of x.split(/[\s,()„”"]+/)) if (NYERS_KULCS.test(szo) && kulcsok.has(szo)) out.add(`${hol}: nyers kulcs: ${szo}`);
  };
  const doc = (scope as Node).ownerDocument ?? (scope as Document);
  const walker = doc.createTreeWalker(scope as Node, NodeFilter.SHOW_TEXT);
  for (let n = walker.nextNode(); n; n = walker.nextNode()) {
    const p = n.parentElement;
    if (p && (p.closest("script, style") || p.closest("[hidden]"))) continue;
    nez(n.textContent ?? "", "szöveg");
  }
  for (const el of Array.from((scope as Element).querySelectorAll?.("[title], [aria-label], [placeholder]") ?? [])) {
    for (const a of ["title", "aria-label", "placeholder"]) {
      const v = el.getAttribute(a);
      if (v) nez(v, a);
    }
  }
  return [...out];
}

// ------------------------------------------------------------------ előkészítés (beforeAll)

/** A jsdom hiányzó részei, a WebSocket-rögzítő és a hamis óra. A `beforeAll`-ban hívandó. */
export function bejaroElokeszit(): void {
  i18nBetolt();
  if (typeof globalThis.ResizeObserver === "undefined") {
    (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = class {
      observe() {}
      unobserve() {}
      disconnect() {}
    };
  }
  if (typeof globalThis.IntersectionObserver === "undefined") {
    (globalThis as unknown as { IntersectionObserver: unknown }).IntersectionObserver = class {
      observe() {}
      unobserve() {}
      disconnect() {}
      takeRecords() {
        return [];
      }
    };
  }
  if (!window.matchMedia) {
    window.matchMedia = ((q: string) => ({
      matches: false,
      media: q,
      onchange: null,
      addListener() {},
      removeListener() {},
      addEventListener() {},
      removeEventListener() {},
      dispatchEvent: () => false,
    })) as unknown as typeof window.matchMedia;
  }
  (HTMLCanvasElement.prototype as unknown as { getContext: () => null }).getContext = () => null;
  if (!URL.createObjectURL) (URL as unknown as { createObjectURL: () => string }).createObjectURL = () => "blob:tesztkor";
  if (!URL.revokeObjectURL) (URL as unknown as { revokeObjectURL: () => void }).revokeObjectURL = () => {};
  // Fájlválasztó megnyitása, letöltés, új ablak, vágólap: mellékhatásként számoljuk (a jsdom ezeket nem csinálja)
  vi.spyOn(HTMLInputElement.prototype, "click").mockImplementation(function (this: HTMLInputElement) {
    if (this.type === "file") rogzito.sideEffects++;
    else HTMLElement.prototype.click.call(this);
  });
  vi.spyOn(HTMLAnchorElement.prototype, "click").mockImplementation(() => {
    rogzito.sideEffects++;
  });
  window.open = (() => {
    rogzito.sideEffects++;
    return null;
  }) as typeof window.open;
  Object.defineProperty(navigator, "clipboard", {
    configurable: true,
    value: {
      writeText: () => {
        rogzito.sideEffects++;
        return Promise.resolve();
      },
      readText: () => {
        rogzito.sideEffects++;
        return Promise.resolve("/home/user/Music2");
      },
    },
  });
  // Azonnali újracsatlakozás: a valódi WebSocket-kliens nincs, mellékhatásként számoljuk
  vi.spyOn(wsSession, "reconnectEngineNow").mockImplementation(() => {
    rogzito.sideEffects++;
  });
  // Hálózat nincs: a letöltést (pl. frissítéskeresés, AutoEq-index) mellékhatásként számoljuk, és elutasítjuk
  globalThis.fetch = (() => {
    rogzito.sideEffects++;
    return Promise.reject(new Error("tesztkör: nincs hálózat"));
  }) as typeof fetch;
  vi.spyOn(wsSession, "sendEngineMessage").mockImplementation((m) => {
    sent.push(JSON.parse(JSON.stringify(m)) as Msg);
    return true;
  });
  // Visszaváltás a régi felületre: oldalcsere volna (a jsdom nem tudja), mellékhatásként számoljuk
  vi.spyOn(wsSession, "switchToClassicUi").mockImplementation(() => {
    rogzito.sideEffects++;
  });
  vi.spyOn(wsSession, "sendEngineBinary").mockImplementation(() => {
    sent.push({ type: "(binaris)" });
    return true;
  });
  // Csak az időzítők hamisak: a késleltetett küldés így várakozás nélkül, terheléstől függetlenül lefut
  vi.useFakeTimers({ toFake: ["setTimeout", "clearTimeout", "setInterval", "clearInterval"] });
}

export function bejaroLezar(): void {
  vi.useRealTimers();
  vi.restoreAllMocks();
}

// ------------------------------------------------------------------ a bejárás

export interface Eredmeny {
  hibak: string[];
  ismert: Record<string, string[]>;
  uzenetek: Msg[];
  javaslat: Record<string, LeltarSor>;
  kulcsok: string[];
  megnyomva: number;
}

function inferRow(el: Element, m1: Msg[], m2: Msg[], newVal: string | number | null): LeltarSor {
  const first = m1.find((m) => m.type !== "get_eq_response") ?? null;
  const uzenet = first?.type ?? null;
  const tag = el.tagName.toLowerCase();
  const type = el.getAttribute("type");
  if (tag === "input" && type === "file") return { fajta: "kihagy", uzenet: null, megj: "fájlválasztó mező" };
  const pathOfValue = () => {
    if (!first || newVal === null) return undefined;
    const hit = Object.entries(flat(first)).filter(([k, v]) => k !== "type" && k !== "seq" && same(v, newVal));
    return hit.length === 1 ? hit[0]![0] : undefined;
  };
  if (tag === "select") return { fajta: "lista", uzenet, mezo: pathOfValue() };
  if (tag === "input" && !["checkbox", "radio", "button", "submit"].includes(type ?? "")) {
    return { fajta: "ertek", uzenet, mezo: pathOfValue() };
  }
  if (tag === "textarea") return { fajta: "ertek", uzenet, mezo: pathOfValue() };
  if (tag === "summary" || el.hasAttribute("aria-expanded")) return { fajta: "lenyito", uzenet };
  const st = stateOf(el);
  if (st !== null && (el.getAttribute("role") === "switch" || type === "checkbox")) {
    const a = first ? flat(first) : {};
    const second = m2.find((m) => m.type === uzenet);
    const b = second ? flat(second) : {};
    const diff = Object.keys(a).filter((k) => k !== "seq" && a[k] !== b[k]);
    return { fajta: "kapcsolo", uzenet, mezo: diff.length === 1 ? diff[0] : undefined };
  }
  if (st !== null) return { fajta: "valaszto", uzenet };
  return { fajta: "gomb", uzenet };
}

export function walk(t: Terulet, leltar: Leltar): Eredmeny {
  const sorok = leltar[t.nev] ?? {};
  const res: Eredmeny = { hibak: [], ismert: {}, uzenetek: [], javaslat: {}, kulcsok: listKeys(t), megnyomva: 0 };

  // Leltárzáró, mindkét irányban
  for (const k of res.kulcsok) if (!sorok[k] && !JAVASLAT) res.hibak.push(`${k}: nincs a leltárban (új vezérlő?)`);
  for (const k of Object.keys(sorok)) if (!res.kulcsok.includes(k)) res.hibak.push(`${k}: a leltárban van, de a nézetben nincs`);

  for (const key of res.kulcsok) {
    const sor = sorok[key];
    if (!sor && !JAVASLAT) continue; // a leltárzáró már jelentette
    mount(t);
    try {
      const find = () => controls(scopeOf(t)).find((c) => c.key === key)?.el ?? null;
      const el = find();
      if (!el) {
        res.hibak.push(`${key}: újrarajzolás után nincs meg`);
        continue;
      }
      if (t.elotolt) elotolt(t, el);
      const problems: string[] = [];
      const bad = (s: string) => problems.push(`${key}: ${s}`);
      const fajta: Fajta = sor?.fajta ?? "gomb";
      const disabled = (el as HTMLButtonElement).disabled === true || el.closest("fieldset[disabled]") !== null;

      if (JAVASLAT && !sor) {
        const st0 = stateOf(el);
        const isValue =
          el instanceof HTMLSelectElement ||
          el instanceof HTMLTextAreaElement ||
          (el instanceof HTMLInputElement && !["checkbox", "radio", "file", "button", "submit"].includes(el.type));
        const newVal = disabled ? null : isValue ? changeValue(el) : el.getAttribute("type") === "file" ? null : (click(el), null);
        const m1 = sent.splice(0);
        let m2: Msg[] = [];
        const el1 = find();
        if (!disabled && el1 && st0 !== null && !isValue) {
          click(el1);
          m2 = sent.splice(0);
        }
        res.javaslat[key] = {
          ...inferRow(el, m1, m2, newVal),
          ...(disabled ? { megj: "LETILTVA az alapállapotban" } : {}),
          pelda: m1.filter((m) => m.type !== "get_eq_response"),
        };
        res.uzenetek.push(...m1, ...m2);
        continue;
      }

      if (fajta === "kihagy") {
        if (!sor?.megj) bad("kihagyott vezérlő indoklás nélkül");
        res.hibak.push(...problems);
        continue;
      }
      if (disabled) {
        bad("az alapállapotban le van tiltva, nem próbálható ki");
        res.hibak.push(...problems);
        continue;
      }
      res.megnyomva++;

      const want = sor!.uzenet;
      const pick = (msgs: Msg[]) => (want ? msgs.find((m) => m.type === want) ?? null : null);
      const fp0 = fingerprint();
      const s0 = stateOf(el);
      const t0 = ownText(el);
      const x0 = el.getAttribute("aria-expanded");

      if (fajta === "ertek" || fajta === "lista") {
        const v = changeValue(el);
        const m1 = sent.splice(0);
        res.uzenetek.push(...m1);
        if (v === null) bad("nincs másik választható érték");
        if (want) {
          const m = pick(m1);
          if (!m) bad(`nem ment ki ${want} (kiment: ${m1.map((x) => x.type).join(", ") || "semmi"})`);
          else if (sor!.mezo && !same(flat(m)[sor!.mezo], v)) {
            bad(`a ${want}.${sor!.mezo} mező ${JSON.stringify(flat(m)[sor!.mezo])}, a beállított érték ${JSON.stringify(v)}`);
          }
        } else if (!changed(fp0, fingerprint())) {
          bad("az állításnak nincs semmilyen hatása");
        }
      } else {
        click(el);
        const m1 = sent.splice(0);
        res.uzenetek.push(...m1);
        const el1 = find();
        const s1 = el1 ? stateOf(el1) : null;
        const msg1 = pick(m1);
        // A választócsoport már aktív elemének megnyomása jogosan nem csinál semmit
        const marAktiv = fajta === "valaszto" && s0 === "true";
        if (want && !msg1 && !marAktiv) bad(`nem ment ki ${want} (kiment: ${m1.map((x) => x.type).join(", ") || "semmi"})`);
        if (!want && !marAktiv && !changed(fp0, fingerprint())) bad("a megnyomásnak nincs semmilyen hatása (halott gomb?)");
        if (msg1 && sor!.mezo && sor!.ertek !== undefined && !same(flat(msg1)[sor!.mezo], sor!.ertek)) {
          bad(`a ${want}.${sor!.mezo} mező ${JSON.stringify(flat(msg1)[sor!.mezo])}, a leltár szerint ${JSON.stringify(sor!.ertek)} kellene`);
        }

        if (fajta === "kapcsolo") {
          if (s0 === null) bad("kapcsolónak nincs aria-állapota");
          else if (!el1 || s1 === s0) bad(`nem kapcsol: az állapota ${s0} maradt`);
          if (el1 && ALLAPOTSZAVAK.has(t0) && ownText(el1) === t0) {
            bad(`a felirata mindkét állapotban „${t0}”`);
          }
          if (el1) {
            click(el1);
            const m2 = sent.splice(0);
            res.uzenetek.push(...m2);
            const el2 = find();
            if (!el2 || stateOf(el2) !== s0) bad(`nem kapcsol vissza: ${s0} → ${s1} → ${el2 ? stateOf(el2) : "eltűnt"}`);
            const msg2 = pick(m2);
            if (want && !msg2) bad(`visszakapcsoláskor nem ment ki ${want}`);
            if (msg1 && msg2 && sor!.mezo && flat(msg1)[sor!.mezo] === flat(msg2)[sor!.mezo]) {
              bad(`a ${want}.${sor!.mezo} mező a két állásban ugyanaz (${JSON.stringify(flat(msg1)[sor!.mezo])})`);
            }
          }
        } else if (fajta === "valaszto") {
          if (!el1 || s1 !== "true") bad(`megnyomva nem lett aktív (állapot: ${s1})`);
          const group = el1?.closest("[role=group], [role=tablist], [role=radiogroup]") ?? el1?.parentElement;
          const active = Array.from(group?.querySelectorAll("[aria-pressed=true], [aria-selected=true], [aria-checked=true]") ?? []);
          if (el1 && active.length !== 1) bad(`a választócsoportban ${active.length} aktív elem van (1 kellene)`);
        } else if (fajta === "lenyito") {
          if (x0 !== null && el1 && el1.getAttribute("aria-expanded") === x0) bad("nem nyílik le (aria-expanded nem változott)");
        }
      }

      if (sor?.ismertHiba) {
        const id = sor.ismertHiba.split(":")[0]!.trim();
        (res.ismert[id] ??= []).push(...problems);
      } else {
        res.hibak.push(...problems);
      }
    } finally {
      unmount();
    }
  }

  // Minden kiment üzenet típusa és mezői a motor forrásához mérve
  const seen = new Map<string, Set<string>>();
  for (const m of res.uzenetek) {
    const set = seen.get(m.type) ?? new Set<string>();
    for (const k of Object.keys(m)) if (k !== "type" && !(m.type === "(binaris)")) set.add(k);
    seen.set(m.type, set);
  }
  for (const [type, fields] of seen) res.hibak.push(...engineProblems(type, [...fields]));
  return res;
}

/**
 * Nyelvi bejárás: a terület minden vezérlőjét egyszer megnyomja (ellenőrzés nélkül), és előtte-utána megnézi, hogy
 * maradt-e magyar szöveg vagy nyers fordítási kulcs. A kulcsok a magyar leltárból jönnek, a felirat alapúak a
 * `kulcsNyelven` szerint lefordítva.
 */
export function nyelviBejaras(t: Terulet, lang: string, engedett: readonly string[]): { hibak: string[]; megnyomva: number } {
  const hibak = new Set<string>();
  let megnyomva = 0;
  const tl: Terulet = { ...t, nyit: t.nyit?.map((k) => kulcsNyelven(k, lang)) };
  mount(tl);
  const kulcsok = teruletKulcsok(tl);
  for (const h of forditasHibak(document.body, engedett)) hibak.add(`megnyitva: ${h}`);
  unmount();
  for (const key of kulcsok) {
    mount(tl);
    try {
      const el = controls(scopeOf(tl)).find((c) => c.key === key)?.el;
      if (!el || (el as HTMLButtonElement).disabled || el.getAttribute("type") === "file") continue;
      const isValue =
        el instanceof HTMLSelectElement ||
        el instanceof HTMLTextAreaElement ||
        (el instanceof HTMLInputElement && !["checkbox", "radio", "button", "submit"].includes(el.type));
      if (isValue) changeValue(el);
      else click(el);
      megnyomva++;
      for (const h of forditasHibak(document.body, engedett)) hibak.add(`${key} után: ${h}`);
    } finally {
      unmount();
    }
  }
  return { hibak: [...hibak], megnyomva };
}

export function javaslatKiir(fajl: string, teruletek: readonly Terulet[], leltar: Leltar, eredmenyek: Map<string, Eredmeny>): void {
  const out: Leltar = {};
  for (const t of teruletek) out[t.nev] = { ...(leltar[t.nev] ?? {}), ...(eredmenyek.get(t.nev)?.javaslat ?? {}) };
  fs.mkdirSync(TESZTKOR_DIR, { recursive: true });
  fs.writeFileSync(path.join(TESZTKOR_DIR, fajl), JSON.stringify(out, null, 1) + "\n");
}
