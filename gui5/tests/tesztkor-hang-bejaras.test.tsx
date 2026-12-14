import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterAll, beforeAll, describe, expect, it, vi } from "vitest";
import { SoundQualityDialog } from "@/components/dialogs/SoundQualityDialog";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { buildSoundViewSlots } from "@/views/SoundView";
import * as wsSession from "@/ws/session";

/**
 * Funkció-tesztkör, 1. lépés: a Hang nézet felület-bejárása motor nélkül (terv-teljes-tesztkor, 2.1 pont).
 *
 * A valódi nézet fut (eszköztár, színpad, DSP-lánc, modulpanelek, a belőlük nyíló menük és ablakok); a WebSocket
 * helyén rögzítő áll. Minden vezérlőt egyszer megnyom, és három dolgot néz:
 *   1. a leltár szerinti üzenet megy-e ki, a vezérlő saját mezőjével, és a motor forrása ismeri-e a típust és a mezőket;
 *   2. a kapcsoló visszakapcsol-e, a választócsoportban pontosan egy aktív-e;
 *   3. a felirat vagy az aria-állapot a két állásban eltér-e (állapotot kimondó felirat nem maradhat ugyanaz).
 * Leltárzáró: a teszt megbukik, ha a nézetben olyan vezérlő van, amely nincs a `tesztkor/hang-leltar.json` listáján,
 * vagy a lista olyat tartalmaz, ami már nincs a nézetben.
 *
 * Szándékosan nem csinál határérték-próbát és nem próbál végig minden opciót: csúszkánál egy érték, választónál egy váltás.
 * Az ismert hibák a leltárban `ismertHiba` jelölést kapnak, és külön `it.fails` esetben látszanak: ha a hibát kijavítják,
 * az az eset bukik meg, és a jelölést törölni kell.
 *
 * Új vezérlő felvétele: `AQ_TESZTKOR_LELTAR=javaslat npx vitest run tests/tesztkor-hang-bejaras.test.tsx` kiírja a
 * `tesztkor/hang-leltar.javaslat.json` fájlt. A javaslat a mostani viselkedésből következtet, ezért a `fajta` mezőt
 * kézzel kell átnézni (kapcsoló vagy választó), mielőtt a sor a leltárba kerül.
 */

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

type Fajta = "kapcsolo" | "valaszto" | "ertek" | "lista" | "gomb" | "lenyito" | "kihagy";

interface LeltarSor {
  fajta: Fajta;
  /** A kimenő üzenet típusa; null: helyi vezérlő (nem küld a motornak, de látható hatása van). */
  uzenet: string | null;
  /** Az üzenet mezője, amelyet ez a vezérlő állít (pontozott út is lehet, pl. "outputs.1.gain"). */
  mezo?: string;
  /** Gombnál és választónál: a `mezo` elvárt értéke (pl. az A/B két gombja 0-t és 1-et küld). */
  ertek?: string | number | boolean;
  /** Ismert hiba azonosítója és leírása: az ellenőrzés fut, de az eredménye a külön `it.fails` esetben jelenik meg. */
  ismertHiba?: string;
  megj?: string;
  /** Csak a javaslatban: az első kiment üzenet, hogy a sort kézzel ki lehessen tölteni. A teszt nem olvassa. */
  pelda?: unknown;
}

type Leltar = Record<string, Record<string, LeltarSor>>;

const TESZTKOR_DIR = path.resolve(process.cwd(), "tests/tesztkor");
const LELTAR_FILE = path.join(TESZTKOR_DIR, "hang-leltar.json");
const JAVASLAT = process.env.AQ_TESZTKOR_LELTAR === "javaslat";
const LELTAR: Leltar = fs.existsSync(LELTAR_FILE) ? (JSON.parse(fs.readFileSync(LELTAR_FILE, "utf8")) as Leltar) : {};

// ------------------------------------------------------------------ a motor forrása (a protokoll igazsága)

const ENGINE_SRC = fs.readFileSync(path.resolve(process.cwd(), "../include/ws_bridge.hpp"), "utf8");
/** Az üzenetkezelő elejétől ennyi karakteren belül kell a mező olvasásának lennie. */
const ENGINE_ABLAK = 3500;
/**
 * Ezeknél a kezelő külön függvényt hív, és az olvassa a mezőket. Az első név hívásának ott kell lennie a kezelő
 * elején (így a táblázat nem avulhat el észrevétlenül); a mezőket a felsorolt függvények törzsében keressük.
 */
const ENGINE_FUGGVENY: Record<string, string[]> = {
  set_multiout: ["handleSetMultiOut"],
  set_way_eq: ["handleSetWayEq", "parseWayEq"],
};
/** Minden DSP-üzenet közös mezői: a kezelőlánc előtt olvassa a motor. */
const ENGINE_KOZOS = ["val", "seq", "zone"];

function engineProblems(type: string, fields: readonly string[]): string[] {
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
    const def = ENGINE_SRC.search(new RegExp(`\\b(?:void|bool)\\s+${fn}\\s*\\(const json::Value&`));
    if (def < 0) out.push(`${type}: a motor forrásában nincs ${fn} függvény`);
    else windows.push(ENGINE_SRC.slice(def, def + ENGINE_ABLAK));
  }
  for (const f of fields) {
    const lit = `"${f}"`;
    if (ENGINE_KOZOS.includes(f) ? ENGINE_SRC.includes(lit) : windows.some((w) => w.includes(lit))) continue;
    out.push(`${type}: a motor kezelője nem olvas "${f}" mezőt`);
  }
  return out;
}

// ------------------------------------------------------------------ kiinduló állapot

const INITIAL = {
  dsp: useDspStore.getState(),
  sys: useSystemStore.getState(),
  player: usePlayerStore.getState(),
  tools: useToolsStore.getState(),
};

const MODULOK = [
  "eq", "convolver", "loudness", "magic", "crossfeed", "stereo", "bass", "mono", "autogain", "limiter", "outstage",
] as const;

// Hat sáv: a sávcsökkentő gomb csak öt fölött él
const SAVOK = [
  { type: 1, mode: 0, slope: 0, freq: 60, gain: 2, q: 1, width: 1 },
  { type: 1, mode: 0, slope: 0, freq: 100, gain: 3, q: 1, width: 1 },
  { type: 1, mode: 0, slope: 0, freq: 400, gain: -1, q: 1, width: 1 },
  { type: 1, mode: 0, slope: 0, freq: 1000, gain: -2, q: 1.4, width: 1 },
  { type: 1, mode: 0, slope: 0, freq: 3000, gain: 1, q: 2, width: 1 },
  { type: 1, mode: 0, slope: 0, freq: 8000, gain: 1.5, q: 0.7, width: 1 },
];

function multiout(mode: "zones" | "crossover") {
  const way = () => ({ on: true, bands: [{ type: "bell", freq: 1000, gain: -3, q: 1 }] });
  return {
    enabled: true,
    mode,
    slope: 24,
    crossovers: [2000],
    outputs: [
      { sink: "a", band: 0, gain: 0, delay: 0, invert: false, enabled: true, way: way() },
      { sink: "b", band: 1, gain: 0, delay: 0, invert: false, enabled: true, way: way() },
    ],
    sinks: [
      { name: "a", desc: "A kimenet" },
      { name: "b", desc: "B kimenet" },
    ],
  };
}

function baseline(extra: Record<string, unknown> = {}): void {
  localStorage.clear();
  useSystemStore.setState(INITIAL.sys, true);
  usePlayerStore.setState(INITIAL.player, true);
  useToolsStore.setState(INITIAL.tools, true);
  useAppStore.setState({ connectionPhase: "connected", lang: "hu" });
  const modes = { eq: 0, loudness: 0, mono: 0, subsonic: 0, limiterOversampling: 0 };
  const d = INITIAL.dsp;
  useDspStore.setState(
    {
      ...d,
      hasEngineState: true,
      caps: ["multiout", "quality"],
      modules: Object.fromEntries(MODULOK.map((m) => [m, true])),
      multiout: multiout("crossover"),
      outputSinks: [
        { name: "a", desc: "A kimenet", active: true },
        { name: "b", desc: "B kimenet" },
      ],
      currentSink: "a",
      bands: SAVOK.map((b) => ({ ...b })),
      bandsR: SAVOK.map((b) => ({ ...b })),
      selectedBandIndex: 1,
      presetsDoc: {
        version: 1,
        active: "Első",
        presets: {
          Első: { bands: SAVOK.map((b) => ({ ...b })), preamp: 0, eqMode: 0 },
          Második: { bands: SAVOK.slice(0, 2).map((b) => ({ ...b })), preamp: -2, eqMode: 0 },
        },
      },
      ir: { name: "proba.wav", id: "ir1", sr: 48000, channels: 2, frames: 1000 },
      // Minden feltételes vezérlő látsszon: a segédkapcsolók bekapcsolva, a motor jelenti a Mono módjait
      loudness: { ...d.loudness, mode: 0, hclip: true },
      bass: { ...d.bass, floorActive: true },
      limiter: { ...d.limiter, alr: true },
      stereo: { ...d.stereo, softclip: true },
      monoBass: { ...d.monoBass, mode: 0, subMode: 0, subsonicHz: 20 },
      quality: {
        tier: "balanced",
        undo: true,
        liveCapMs: 30,
        live: { ms: 5, overrides: [], modes },
        player: { ms: 5, ownChain: true, modes },
        notImplemented: [],
      },
      ...extra,
    } as never,
    true
  );
}

// ------------------------------------------------------------------ területek (mit renderelünk, mit nyitunk meg)

interface Terulet {
  nev: string;
  mit: "eszkoztar" | "szinpad" | "inspektor" | "hangminoseg";
  allapot?: Record<string, unknown>;
  /** A bejárás előtt sorban megnyomott vezérlők kulcsa (menü, ablak megnyitása). */
  nyit?: string[];
  /** A bejárt rész CSS-szelektora a dokumentumban (alapértelmezés: az egész). */
  belul?: string;
  /** Csak az erre illő kulcsok (a többit másik terület járja be). */
  csak?: RegExp;
  /** A bekérő ablak mezőjébe írt érték a gombok megnyomása előtt (név vagy szám). */
  elotolt?: string;
}

const POPUP = ".aq-dialog-popup";
/** Megerősítő ablak (a mögötte nyitva maradó ablaktól megkülönböztetve). */
const MEGEROSITO = "[role=alertdialog]";

const TERULETEK: Terulet[] = [
  { nev: "Eszköztár", mit: "eszkoztar" },
  { nev: "Eszköztár – zónagombok", mit: "eszkoztar", allapot: { multiout: multiout("zones") }, csak: /^btn-zone-/ },
  { nev: "Eszköztár – profilmenü", mit: "eszkoztar", nyit: ["btn-preset-more"], belul: ".aq-popover-panel" },
  { nev: "Profil – mentés új profilként", mit: "eszkoztar", nyit: ["btn-preset-more", "button[button]:Mentés új profilként"], belul: POPUP, elotolt: "Tesztkör profil" },
  { nev: "Profil – átnevezés", mit: "eszkoztar", nyit: ["btn-preset-more", "button[button]:Aktív profil átnevezése"], belul: POPUP, elotolt: "Tesztkör profil" },
  { nev: "Profil – törlés", mit: "eszkoztar", nyit: ["btn-preset-more", "button[button]:Aktív profil törlése"], belul: MEGEROSITO },
  { nev: "EQ fejléc", mit: "szinpad", allapot: { selectedModule: "eq", stageMode: "curve", eqZoomX: 2, eqDbRange: 24, eqAutoFit: false } },
  { nev: "EQ fejléc – külön bal/jobb", mit: "szinpad", allapot: { selectedModule: "eq", stageMode: "curve", eqSplit: true }, csak: /^btn-eq-ch-/ },
  { nev: "EQ – csatornák összevonása", mit: "szinpad", allapot: { selectedModule: "eq", stageMode: "curve", eqSplit: true }, nyit: ["btn-eq-split"], belul: MEGEROSITO },
  { nev: "Színpad – analóg", mit: "szinpad", allapot: { stageMode: "analog" } },
  { nev: "Színpad – vízesés", mit: "szinpad", allapot: { stageMode: "waterfall" } },
  { nev: "Vízesés – beállítások", mit: "szinpad", allapot: { stageMode: "waterfall" }, nyit: ["btn-wf-settings"], belul: ".aq-popover-panel" },
  { nev: "DSP-lánc", mit: "inspektor", allapot: { moduleParamsOpen: false } },
  ...[...MODULOK, "outputs" as const].map(
    (m): Terulet => ({
      nev: `Modul – ${m}`,
      mit: "inspektor",
      allapot: { selectedModule: m, moduleParamsOpen: true },
      belul: "[data-dsp-params]",
    })
  ),
  { nev: "EQ – sávcsökkentés", mit: "inspektor", allapot: { selectedModule: "eq", moduleParamsOpen: true }, nyit: ["btn-reduce-bands"], belul: POPUP, elotolt: "3" },
  { nev: "Konvolver – IR törlése", mit: "inspektor", allapot: { selectedModule: "convolver", moduleParamsOpen: true }, nyit: ["btn-conv-clear"], belul: MEGEROSITO },
  { nev: "Kimenetek – zóna mód", mit: "inspektor", allapot: { selectedModule: "outputs", moduleParamsOpen: true, multiout: multiout("zones") }, belul: "[data-dsp-params]", csak: /^btn-mo-edit-zone-/ },
  { nev: "Way EQ", mit: "inspektor", allapot: { selectedModule: "outputs", moduleParamsOpen: true }, nyit: ["btn-mo-wayeq-0"], belul: '[data-testid="wayeq-dialog"]' },
  { nev: "Way EQ – visszaállítás", mit: "inspektor", allapot: { selectedModule: "outputs", moduleParamsOpen: true }, nyit: ["btn-mo-wayeq-0", "btn-wayeq-reset"], belul: MEGEROSITO },
  { nev: "Hangminőség ablak", mit: "hangminoseg", belul: '[data-testid="dialog-sound-quality"]' },
];

// ------------------------------------------------------------------ DOM-segédek

const VEZERLO = "button, input, select, textarea, summary, [role=switch], [role=menuitem], [role=tab], [role=slider], a[href]";

function ownText(el: Element): string {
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
  if (id && !/^(:|«|_r_)/.test(id)) return `#${id}`;
  const name = el.getAttribute("aria-label") || ownText(el) || ownText(el.closest("label") ?? el);
  return `${tag}${type ? `[${type}]` : ""}:${name.slice(0, 40)}`;
}

function controls(scope: ParentNode | null): Array<{ key: string; el: Element }> {
  const seen = new Map<string, number>();
  return Array.from(scope?.querySelectorAll(VEZERLO) ?? []).map((el) => {
    const k = baseKey(el);
    const n = seen.get(k) ?? 0;
    seen.set(k, n + 1);
    return { key: n ? `${k}#${n}` : k, el };
  });
}

function stateOf(el: Element): string | null {
  if (el instanceof HTMLInputElement && (el.type === "checkbox" || el.type === "radio")) return String(el.checked);
  return el.getAttribute("aria-checked") ?? el.getAttribute("aria-pressed") ?? el.getAttribute("aria-selected");
}

function setValue(el: HTMLInputElement | HTMLSelectElement | HTMLTextAreaElement, value: string): void {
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

/** A késleltetett küldések lefuttatása (EQ-sáv 40 ms, profil automatikus mentése 900 ms): hamis órával, várakozás nélkül. */
function tick(): void {
  act(() => {
    vi.advanceTimersByTime(1000);
  });
}

function click(el: Element): void {
  act(() => (el as HTMLElement).click());
  tick();
}

/** Egy érték megváltoztatása; visszaadja az új értéket (szám, ha annak olvasható). */
function changeValue(el: Element): string | number | null {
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
  if (el instanceof HTMLInputElement || el instanceof HTMLTextAreaElement) {
    setValue(el, "Tesztkör");
    return "Tesztkör";
  }
  return null;
}

function flat(obj: unknown, prefix = "", out: Record<string, unknown> = {}): Record<string, unknown> {
  if (obj !== null && typeof obj === "object") {
    for (const [k, v] of Object.entries(obj as Record<string, unknown>)) flat(v, prefix ? `${prefix}.${k}` : k, out);
  } else {
    out[prefix] = obj;
  }
  return out;
}

const same = (a: unknown, b: unknown) =>
  typeof a === "number" && typeof b === "number" ? Math.abs(a - b) < 1e-6 : a === b || Number(a) === Number(b);

// ------------------------------------------------------------------ a bejárás

type Msg = { type: string } & Record<string, unknown>;
const sent: Msg[] = [];
let sideEffects = 0;

let container: HTMLDivElement;
let root: Root;

function mount(t: Terulet): void {
  baseline(t.allapot);
  if (t.mit === "hangminoseg") useSystemStore.getState().openModal("soundQuality");
  const slots = buildSoundViewSlots();
  const node: ReactNode =
    t.mit === "eszkoztar" ? slots.toolbar : t.mit === "szinpad" ? slots.stage : t.mit === "inspektor" ? slots.inspector : <SoundQualityDialog />;
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  act(() => root.render(<div>{node}</div>));
  for (const k of t.nyit ?? []) {
    const hit = controls(document.body).find((c) => c.key === k);
    if (!hit) throw new Error(`${t.nev}: a megnyitáshoz kellő vezérlő nincs meg: ${k}`);
    click(hit.el);
  }
  tick();
  sent.length = 0;
  sideEffects = 0;
}

function unmount(): void {
  act(() => root.unmount());
  container.remove();
  document.body.innerHTML = "";
}

function scopeOf(t: Terulet): ParentNode | null {
  return t.belul ? document.querySelector(t.belul) : document.body;
}

function listKeys(t: Terulet): string[] {
  mount(t);
  const keys = controls(scopeOf(t))
    .map((c) => c.key)
    .filter((k) => !t.csak || t.csak.test(k));
  unmount();
  return keys;
}

/** Bármi, amiből látszik, hogy a kattintásnak hatása volt: DOM, a tárolók, vagy rögzített mellékhatás. */
function fingerprint(): unknown[] {
  return [
    document.body.innerHTML,
    useDspStore.getState(),
    useSystemStore.getState(),
    usePlayerStore.getState(),
    useToolsStore.getState(),
    useAppStore.getState(),
    sideEffects,
  ];
}
const changed = (a: unknown[], b: unknown[]) => a.some((x, i) => x !== b[i]);

let ALLAPOTSZAVAK = new Set<string>();

interface Eredmeny {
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
  if (tag === "input" && (type === "range" || type === "number" || type === "text" || type === null)) {
    return { fajta: "ertek", uzenet, mezo: pathOfValue() };
  }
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

function walk(t: Terulet): Eredmeny {
  const sorok = LELTAR[t.nev] ?? {};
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
      if (t.elotolt) {
        const txt = scopeOf(t)?.querySelector<HTMLInputElement>("input:not([type=checkbox]):not([type=radio])");
        if (txt && txt !== el) setValue(txt, t.elotolt);
        sent.length = 0;
      }
      const problems: string[] = [];
      const bad = (s: string) => problems.push(`${key}: ${s}`);
      const fajta: Fajta = sor?.fajta ?? "gomb";
      const disabled = (el as HTMLButtonElement).disabled === true || el.closest("fieldset[disabled]") !== null;

      if (JAVASLAT && !sor) {
        const st0 = stateOf(el);
        const isValue = el instanceof HTMLSelectElement || (el instanceof HTMLInputElement && !["checkbox", "radio", "file"].includes(el.type));
        const newVal = isValue ? changeValue(el) : (el.getAttribute("type") === "file" ? null : (click(el), null));
        const m1 = sent.splice(0);
        let m2: Msg[] = [];
        const el1 = find();
        if (el1 && st0 !== null && !isValue) {
          click(el1);
          m2 = sent.splice(0);
        }
        res.javaslat[key] = { ...inferRow(el, m1, m2, newVal), pelda: m1.find((m) => m.type !== "get_eq_response") };
        res.uzenetek.push(...m1, ...m2);
        continue;
      }

      if (fajta === "kihagy") {
        if (!sor?.megj) bad("kihagyott vezérlő indoklás nélkül");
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

// ------------------------------------------------------------------ a tesztek

const eredmenyek = new Map<string, Eredmeny>();
let walkMs = 0;

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  const hu = window.AQ_I18N.hu ?? {};
  // Állapotot kimondó feliratok: ilyen szöveg a két állásban nem maradhat ugyanaz
  ALLAPOTSZAVAK = new Set(
    ["mod.btnOn", "mod.btnOff", "mod.on", "mod.off", "mo.outOn"].map((k) => hu[k]).filter((s): s is string => Boolean(s))
  );
  for (const w of ["Be", "Ki", "BE", "KI"]) ALLAPOTSZAVAK.add(w);

  if (typeof globalThis.ResizeObserver === "undefined") {
    (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = class {
      observe() {}
      unobserve() {}
      disconnect() {}
    };
  }
  (HTMLCanvasElement.prototype as unknown as { getContext: () => null }).getContext = () => null;
  if (!URL.createObjectURL) (URL as unknown as { createObjectURL: () => string }).createObjectURL = () => "blob:tesztkor";
  if (!URL.revokeObjectURL) (URL as unknown as { revokeObjectURL: () => void }).revokeObjectURL = () => {};
  // Fájlválasztó megnyitása és letöltés: mellékhatásként számoljuk (a jsdom nem nyit ablakot és nem tölt le)
  vi.spyOn(HTMLInputElement.prototype, "click").mockImplementation(function (this: HTMLInputElement) {
    if (this.type === "file") sideEffects++;
    else HTMLElement.prototype.click.call(this);
  });
  vi.spyOn(HTMLAnchorElement.prototype, "click").mockImplementation(() => {
    sideEffects++;
  });
  vi.spyOn(wsSession, "sendEngineMessage").mockImplementation((m) => {
    sent.push(JSON.parse(JSON.stringify(m)) as Msg);
    return true;
  });
  vi.spyOn(wsSession, "sendEngineBinary").mockImplementation(() => {
    sent.push({ type: "(binaris)" });
    return true;
  });

  // Csak az időzítők hamisak: a késleltetett küldés így várakozás nélkül, terheléstől függetlenül lefut
  vi.useFakeTimers({ toFake: ["setTimeout", "clearTimeout"] });

  const t0 = performance.now();
  for (const t of TERULETEK) eredmenyek.set(t.nev, walk(t));
  walkMs = performance.now() - t0;
}, 180_000);

afterAll(() => {
  vi.useRealTimers();
  vi.restoreAllMocks();
  if (JAVASLAT) {
    const out: Leltar = {};
    for (const t of TERULETEK) out[t.nev] = { ...(LELTAR[t.nev] ?? {}), ...(eredmenyek.get(t.nev)?.javaslat ?? {}) };
    fs.mkdirSync(TESZTKOR_DIR, { recursive: true });
    fs.writeFileSync(path.join(TESZTKOR_DIR, "hang-leltar.javaslat.json"), JSON.stringify(out, null, 1) + "\n");
  }
});

describe.runIf(JAVASLAT)("Tesztkör 1: leltárjavaslat (csak kézi futtatásra)", () => {
  it("a javaslat minden területre elkészült", () => {
    expect(eredmenyek.size).toBe(TERULETEK.length);
  });
});

describe.skipIf(JAVASLAT)("Tesztkör 1: a Hang nézet felület-bejárása", () => {
  for (const t of TERULETEK) {
    it(`${t.nev}: minden vezérlő a leltár szerint működik`, () => {
      const r = eredmenyek.get(t.nev)!;
      expect(r.kulcsok.length, "a területen nincs egyetlen vezérlő sem").toBeGreaterThan(0);
      expect(r.hibak).toEqual([]);
    });
  }

  it("a bejárás nem üres: legalább 300 vezérlő, és a fő üzenettípusok kimentek", () => {
    const all = [...eredmenyek.values()];
    const kulcs = all.reduce((n, r) => n + r.kulcsok.length, 0);
    const nyomva = all.reduce((n, r) => n + r.megnyomva, 0);
    const tipusok = new Set(all.flatMap((r) => r.uzenetek.map((m) => m.type)));
    console.info(`[tesztkör] ${TERULETEK.length} terület, ${kulcs} vezérlő, ${nyomva} megnyomva, ${tipusok.size} üzenettípus, ${Math.round(walkMs)} ms\n[tesztkör] üzenettípusok: ${[...tipusok].sort().join(", ")}`);
    expect(kulcs).toBeGreaterThanOrEqual(300);
    for (const ty of ["set_eq", "set_module_eq", "set_limiter", "set_multiout", "set_way_eq", "set_quality_tier", "save_presets"]) {
      expect(tipusok.has(ty), ty).toBe(true);
    }
  });

  it("a motor-ellenőrző nem létező típust és mezőt elutasít (a védőháló maga működik)", () => {
    expect(engineProblems("set_crossfeed", ["fcut", "feed", "preset"])).toEqual([]);
    expect(engineProblems("set_crossfeed", ["nincs_ilyen_mezo"])).toHaveLength(1);
    expect(engineProblems("set_nincs_ilyen", [])).toHaveLength(1);
    expect(engineProblems("set_module_nincs", ["val"])).toHaveLength(1);
  });
});

/**
 * A tesztkör 1. lépésében megerősített hibák (F19, F4, F6), a J1 javítás után sima esetként. Az `ismertHiba`
 * jelölés a leltárban megmarad eszköznek: új ismert hibánál ott jelölendő, és külön `it.fails` esetben látszik.
 */
describe.skipIf(JAVASLAT)("Tesztkör 1: a javított hibák (F19, F4, F6) a Hang nézetben", () => {
  const ismert = (id: string) => [...eredmenyek.values()].flatMap((r) => r.ismert[id] ?? []);

  it("a leltárban nincs ismertHiba jelölés, és a bejárás sem gyűjtött ilyet", () => {
    const ids = new Set<string>();
    for (const sorok of Object.values(LELTAR)) {
      for (const s of Object.values(sorok)) if (s.ismertHiba) ids.add(s.ismertHiba.split(":")[0]!.trim());
    }
    expect([...ids]).toEqual([]);
    expect(ismert("F19")).toEqual([]);
  });

  it("F19: a 2. kimenet kapcsolójának felirata kikapcsolva „KI”, bekapcsolva „BE” (mint a többi modulkapcsoló)", () => {
    mount(TERULETEK.find((x) => x.nev === "Modul – outputs")!);
    try {
      const sw = () => document.querySelector<HTMLButtonElement>('[data-testid="mo-card-1"] [role="switch"]');
      expect(sw()).not.toBeNull();
      expect(sw()!.getAttribute("aria-checked")).toBe("true");
      expect(ownText(sw()!)).toBe("BE");
      click(sw()!);
      expect(sw()!.getAttribute("aria-checked")).toBe("false");
      expect(ownText(sw()!)).toBe("KI");
      const m = sent.filter((x) => x.type === "set_multiout").pop() as { outputs?: Array<{ enabled?: boolean }> } | undefined;
      expect(m?.outputs?.[1]?.enabled).toBe(false);
    } finally {
      unmount();
    }
  });

  it("F4: az IR törlése a megerősítő ablak ígérete szerint a Convolvert is kikapcsolja (clear_ir, majd set_module_convolver 0)", () => {
    mount(TERULETEK.find((x) => x.nev === "Konvolver – IR törlése")!);
    try {
      const popup = document.querySelector(MEGEROSITO);
      expect(popup).not.toBeNull();
      expect(ownText(popup!)).toContain("A Convolver kikapcsol");
      const torles = popup!.querySelector("button.aq-btn-danger-led");
      expect(torles).not.toBeNull();
      expect(useDspStore.getState().modules.convolver).toBe(true);
      sent.splice(0);
      click(torles!);
      const types = sent.map((m) => m.type);
      expect(types).toContain("clear_ir");
      const off = sent.find((m) => m.type === "set_module_convolver");
      expect(off?.val).toBe(0);
      expect(types.indexOf("clear_ir")).toBeLessThan(types.indexOf("set_module_convolver"));
      expect(useDspStore.getState().modules.convolver).toBe(false);
      expect(useDspStore.getState().ir).toBeNull();
    } finally {
      unmount();
    }
  });

  it("F4: kikapcsolt Convolvernél az IR törlése nem küld fölösleges modulüzenetet", () => {
    baseline();
    useDspStore.setState((s) => ({ modules: { ...s.modules, convolver: false } }));
    sent.splice(0);
    act(() => useDspStore.getState().clearIr());
    expect(sent.map((m) => m.type)).toEqual(["clear_ir"]);
  });

  it("F6: a Kimenetek kapcsoló első megnyomása a több kimenet állapota nélkül sem vész el", () => {
    mount({ nev: "F6", mit: "inspektor", allapot: { moduleParamsOpen: false, multiout: null } });
    try {
      const sw = document.querySelector<HTMLButtonElement>('[data-dsp-switch="outputs"]');
      expect(sw).not.toBeNull();
      expect(sw!.disabled).toBe(false);
      sent.splice(0);
      click(sw!);
      // még nincs állapot: csak lekérdezés megy ki (meglévő üzenet), set_multiout nem
      expect(sent.map((m) => m.type)).toEqual(["get_multiout"]);
      sent.splice(0);
      // a motor válasza (kikapcsolt több kimenet): a kért bekapcsolás most megy ki
      act(() => useDspStore.getState().ingestServerMessage({ type: "multiout", status: { ...multiout("crossover"), enabled: false } } as never));
      tick();
      const m = sent.find((x) => x.type === "set_multiout");
      expect(m?.enabled).toBe(true);
      expect(useDspStore.getState().multiout?.enabled).toBe(true);
      // a következő (lekérdezésre jött) válasz már nem küld újra
      sent.splice(0);
      act(() => useDspStore.getState().ingestServerMessage({ type: "multiout", status: { ...multiout("crossover"), enabled: true } } as never));
      tick();
      expect(sent.filter((x) => x.type === "set_multiout")).toEqual([]);
    } finally {
      unmount();
    }
  });
});
