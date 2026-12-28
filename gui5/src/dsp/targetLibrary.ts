/**
 * Saját célgörbék (React nélkül): adatmodell, kiértékelés, pontszerkesztés, import/export és a helyi tár.
 *
 * - Egy célgörbe = alapgörbe (lapos vagy pontsor) + paraméteres összetevők (dőlés, mély- és magaspolc, csúcsszűrők).
 *   A kiértékelés a meglévő `buildCompositeTarget` (ugyanaz az `eqMath`-szűrőmodell, mint az igazítás összetett
 *   céljánál), ezért itt nincs második szűrőmodell, simító vagy elemző.
 * - A tár a felhasználó gépén van (`localStorage`), verziózott formátumban. Semmi nem törlődik magától: ha betelt,
 *   a mentés hibával visszautasítódik. A tárba és a tesztekbe harmadik féltől származó görbe nem kerül.
 */
import {
  buildCompositeTarget,
  FR_GRID_MAX_HZ,
  FR_GRID_MIN_HZ,
  FrParseError,
  interpolateLogF,
  levelAlignOffset,
  makeLogGrid,
  parseFrequencyResponse,
  smoothVariableOctave,
  type FrCurve,
  type FrParseErrorCode,
  type ShelfSpec,
} from "@/dsp/headphoneTarget";
import { isXlsxFile, OWN_FILE_MAX_BYTES } from "@/dsp/ownMeasurement";
import type { FormFactor, MeasurementRig } from "@/dsp/rigMap";

// ---------------------------------------------------------------- formátumok és korlátok

/** A saját exportfájl azonosítója és verziója. */
export const TARGET_FILE_FORMAT = "aqulify-target";
export const TARGET_FILE_VERSION = 1;
/** A helyi tár azonosítója, verziója és kulcsa. */
export const TARGET_LIBRARY_FORMAT = "aqulify-target-library";
export const TARGET_LIBRARY_VERSION = 1;
export const TARGET_LIBRARY_KEY = "aqulify_targets_v1";
/** A tár legnagyobb mérete (a JSON karakterszáma). A `localStorage` közös a többi helyi adattal (pl. görbe-gyorstár). */
export const TARGET_LIBRARY_MAX_CHARS = 1_500_000;
export const TARGET_LIBRARY_MAX_ITEMS = 200;
/** Egy alapgörbe legfeljebb ennyi pontból állhat. */
export const TARGET_MAX_POINTS = 4000;
/** A kiértékelés mintavételi frekvenciája (a polcok és csúcsok `eqMath`-válaszához) és rácssűrűsége. */
export const TARGET_EVAL_RATE = 48000;
export const TARGET_EVAL_PPO = 24;
/** A pontszerkesztés tartománya. */
export const TARGET_EDIT_MIN_DB = -40;
export const TARGET_EDIT_MAX_DB = 40;

export const TARGET_RIGS: readonly MeasurementRig[] = ["5128", "gras", "711", "hms", "innerfidelity", "headphonecom", "unknown"];
export const TARGET_FORMS: readonly FormFactor[] = ["over-ear", "in-ear", "earbud", "unknown"];

/** A célgörbe felhasználási fajtája (J4 / J4b). A régi bejegyzésekben hiányozhat, ilyenkor a `form`-ból jön. */
export type TargetKind = "headphone" | "iem" | "room";
export const TARGET_KINDS: readonly TargetKind[] = ["headphone", "iem", "room"];
/** Fejhallgatós úton csak ez a két fajta választható/menthető; szobagörbe (`room`) itt nem ajánlható fel. */
export const HEADPHONE_TARGET_KINDS: readonly Exclude<TargetKind, "room">[] = ["headphone", "iem"];

/** Fajta meghatározása az adatlapból: ha `kind` megadott és érvényes, az nyer, különben a `form` dönt. */
export function targetKindFromMeta(meta: Pick<TargetMeta, "kind" | "form">): TargetKind {
  if (meta.kind && TARGET_KINDS.includes(meta.kind)) return meta.kind;
  if (meta.form === "in-ear" || meta.form === "earbud") return "iem";
  return "headphone";
}

/** Fejhallgatós úton használt alapértelmezett fajta (`room` sosem jöhet ki). */
export function headphoneKindFromMeta(meta: Pick<TargetMeta, "kind" | "form">): Exclude<TargetKind, "room"> {
  if (meta.kind === "iem") return "iem";
  if (meta.kind === "headphone") return "headphone";
  return meta.form === "in-ear" || meta.form === "earbud" ? "iem" : "headphone";
}

// ---------------------------------------------------------------- adatmodell

export interface TargetMeta {
  name: string;
  author: string;
  rig: MeasurementRig;
  form: FormFactor;
  /** Opcionális fajta (`headphone` | `iem` | `room`); a tár verziója marad 1. */
  kind?: TargetKind;
  description: string;
  /** Szabad szöveg; alapból üres (nem találjuk ki). */
  license: string;
  source: string;
  /** ISO időpontok. */
  createdAt: string;
  modifiedAt: string;
}

export interface TargetComponents {
  /** Dőlés dB/oktávban, `tiltRefHz`-en 0 dB. */
  tiltDbPerOct: number;
  tiltRefHz: number;
  bassShelf: ShelfSpec;
  trebleShelf: ShelfSpec;
  peaks: ShelfSpec[];
}

export interface TargetCurveDoc {
  id: string;
  meta: TargetMeta;
  /** Alapgörbe: null = lapos (0 dB), különben pontsor. */
  base: FrCurve | null;
  components: TargetComponents;
}

export const NEUTRAL_COMPONENTS: TargetComponents = {
  tiltDbPerOct: 0,
  tiltRefHz: 1000,
  bassShelf: { gainDb: 0, freqHz: 105, q: 0.7 },
  trebleShelf: { gainDb: 0, freqHz: 10000, q: 0.7 },
  peaks: [],
};

/** Az új púp kezdőértékei. */
export const NEW_PEAK: Readonly<ShelfSpec> = { freqHz: 1000, gainDb: 0, q: 1 };

export function neutralComponents(): TargetComponents {
  return {
    ...NEUTRAL_COMPONENTS,
    bassShelf: { ...NEUTRAL_COMPONENTS.bassShelf },
    trebleShelf: { ...NEUTRAL_COMPONENTS.trebleShelf },
    peaks: [],
  };
}

/** Igaz, ha az összetevők nem változtatnak az alapgörbén. */
export function componentsAreNeutral(c: TargetComponents): boolean {
  return (
    c.tiltDbPerOct === 0 && c.bassShelf.gainDb === 0 && c.trebleShelf.gainDb === 0 && c.peaks.every((p) => p.gainDb === 0)
  );
}

let idCounter = 0;
export function newTargetId(): string {
  idCounter = (idCounter + 1) % 1_000_000;
  return `t${Date.now().toString(36)}${Math.floor(Math.random() * 1e6).toString(36)}${idCounter.toString(36)}`;
}

export function createTargetDoc(
  meta: Partial<TargetMeta> & { name: string },
  base: FrCurve | null = null,
  components: TargetComponents = neutralComponents(),
  now = new Date().toISOString()
): TargetCurveDoc {
  return {
    id: newTargetId(),
    meta: {
      author: "",
      rig: "unknown",
      form: "unknown",
      description: "",
      license: "",
      source: "",
      createdAt: now,
      modifiedAt: now,
      ...meta,
    },
    base: base ? { freq: base.freq.slice(), db: base.db.slice() } : null,
    components,
  };
}

// ---------------------------------------------------------------- kiértékelés és sütés

/** A kiértékelés közös rácsa: 20 Hz – 20 kHz, 24 pont/oktáv (ugyanaz, mint az igazításé). */
export function targetGrid(): number[] {
  return makeLogGrid(FR_GRID_MIN_HZ, FR_GRID_MAX_HZ, TARGET_EVAL_PPO);
}

/** A célgörbe értéke a rács pontjain: alapgörbe + összetevők, a `buildCompositeTarget`-tel. */
export function evaluateTarget(doc: TargetCurveDoc, grid: readonly number[] = targetGrid()): number[] {
  const c = doc.components;
  return buildCompositeTarget(grid, doc.base, {
    tiltDbPerOct: c.tiltDbPerOct,
    tiltRefHz: c.tiltRefHz,
    bassShelf: c.bassShelf,
    trebleShelf: c.trebleShelf,
    peaks: c.peaks,
    sampleRate: TARGET_EVAL_RATE,
  });
}

/** A célgörbe kiszámolt pontsora (ez kerül az igazításba és a CSV / szöveges exportba). */
export function targetToCurve(doc: TargetCurveDoc): FrCurve {
  const freq = targetGrid();
  return { freq, db: evaluateTarget(doc, freq) };
}

/** Sütés: minden összetevő bekerül az alapgörbébe, az összetevők nullára állnak (a polcok frekvenciája megmarad). */
export function bakeTarget(doc: TargetCurveDoc): TargetCurveDoc {
  const c = doc.components;
  return {
    ...doc,
    base: targetToCurve(doc),
    components: {
      tiltDbPerOct: 0,
      tiltRefHz: c.tiltRefHz,
      bassShelf: { ...c.bassShelf, gainDb: 0 },
      trebleShelf: { ...c.trebleShelf, gainDb: 0 },
      peaks: [],
    },
  };
}

// ---------------------------------------------------------------- pontszerkesztés (az alapgörbén)

/** Az alapgörbe pontjai; a lapos alap két pont (20 Hz és 20 kHz, 0 dB). */
export function basePoints(doc: TargetCurveDoc): FrCurve {
  if (doc.base) return doc.base;
  return { freq: [FR_GRID_MIN_HZ, FR_GRID_MAX_HZ], db: [0, 0] };
}

const clamp = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v));
/** A szomszédos pontok közti legkisebb arány (a frekvenciák szigorúan növekvők maradnak). */
const MIN_RATIO = 1.002;

/** Egy pont áthelyezése: a frekvencia a szomszédok közé, a szint a megengedett tartományba szorul. */
export function movePoint(curve: FrCurve, index: number, freqHz: number, db: number): FrCurve {
  const n = curve.freq.length;
  if (index < 0 || index >= n || !Number.isFinite(freqHz) || !Number.isFinite(db)) return curve;
  // A szélső pont a mért tartomány szélén maradhat (pl. 10 Hz), de húzva nem kerülhet 20 Hz – 20 kHz-en kívülre.
  const lo = index > 0 ? curve.freq[index - 1]! * MIN_RATIO : Math.min(FR_GRID_MIN_HZ, curve.freq[0]!);
  const hi = index < n - 1 ? curve.freq[index + 1]! / MIN_RATIO : Math.max(FR_GRID_MAX_HZ, curve.freq[n - 1]!);
  const f = lo <= hi ? clamp(freqHz, lo, hi) : curve.freq[index]!;
  const freq = curve.freq.slice();
  const out = curve.db.slice();
  freq[index] = Math.round(f * 100) / 100;
  if (index > 0 && freq[index]! <= freq[index - 1]!) freq[index] = curve.freq[index]!;
  if (index < n - 1 && freq[index]! >= freq[index + 1]!) freq[index] = curve.freq[index]!;
  out[index] = Math.round(clamp(db, TARGET_EDIT_MIN_DB, TARGET_EDIT_MAX_DB) * 100) / 100;
  return { freq, db: out };
}

/**
 * Új pont a megadott frekvencián, a görbe ottani értékével (a görbe alakja nem változik). Ha túl közel esne egy
 * meglévő ponthoz, vagy a pontszám elérte a korlátot, a görbe változatlan. Visszaadja az új pont indexét is.
 */
export function addPoint(curve: FrCurve, freqHz: number): { curve: FrCurve; index: number } {
  const f = Math.round(clamp(freqHz, FR_GRID_MIN_HZ, FR_GRID_MAX_HZ) * 100) / 100;
  if (curve.freq.length >= TARGET_MAX_POINTS) return { curve, index: -1 };
  let i = 0;
  while (i < curve.freq.length && curve.freq[i]! < f) i++;
  const near = (g: number | undefined) => g !== undefined && Math.max(g, f) / Math.min(g, f) < MIN_RATIO;
  if (near(curve.freq[i]) || near(curve.freq[i - 1])) return { curve, index: -1 };
  const db = Math.round(interpolateLogF(curve, [f])[0]! * 100) / 100;
  return {
    curve: { freq: [...curve.freq.slice(0, i), f, ...curve.freq.slice(i)], db: [...curve.db.slice(0, i), db, ...curve.db.slice(i)] },
    index: i,
  };
}

/** Pont törlése; legalább két pont mindig marad. */
export function removePoint(curve: FrCurve, index: number): FrCurve {
  if (curve.freq.length <= 2 || index < 0 || index >= curve.freq.length) return curve;
  return {
    freq: curve.freq.filter((_, i) => i !== index),
    db: curve.db.filter((_, i) => i !== index),
  };
}

/** A görbe tartománya 20 Hz – 20 kHz-re szűkítve (a szerkesztés és a kiértékelés tartománya). */
function editRange(curve: FrCurve): [number, number] {
  const lo = clamp(curve.freq[0]!, FR_GRID_MIN_HZ, FR_GRID_MAX_HZ);
  const hi = clamp(curve.freq[curve.freq.length - 1]!, FR_GRID_MIN_HZ, FR_GRID_MAX_HZ);
  return hi / lo > 1.5 ? [lo, hi] : [FR_GRID_MIN_HZ, FR_GRID_MAX_HZ];
}

/** Átmintázás oktávonként `pointsPerOctave` pontra (ritkítás, hogy a pontok húzhatók legyenek). */
export function resampleCurve(curve: FrCurve, pointsPerOctave: number): FrCurve {
  const [lo, hi] = editRange(curve);
  const freq = makeLogGrid(lo, hi, pointsPerOctave).map((f) => Math.round(f * 100) / 100);
  return { freq, db: interpolateLogF(curve, freq).map((d) => Math.round(d * 1000) / 1000) };
}

/** Állandó szélességű (oktávtört) simítás a meglévő `smoothVariableOctave`-val, 24 pont/okt rácson. */
export function smoothCurve(curve: FrCurve, widthOctaves: number): FrCurve {
  const [lo, hi] = editRange(curve);
  const freq = makeLogGrid(lo, hi, TARGET_EVAL_PPO).map((f) => Math.round(f * 100) / 100);
  const db = smoothVariableOctave(freq, interpolateLogF(curve, freq), {
    lowOctaves: widthOctaves,
    highOctaves: widthOctaves,
  });
  return { freq, db: db.map((d) => Math.round(d * 1000) / 1000) };
}

// ---------------------------------------------------------------- szintillesztés importnál

export type ImportAlign = "1k" | "band";

/** 1 kHz-en 0 dB, vagy a 200 Hz – 4 kHz sáv átlaga 0 dB (a meglévő `levelAlignOffset`-tel). */
export function alignCurve(curve: FrCurve, mode: ImportAlign): FrCurve {
  let offset: number;
  if (mode === "1k") {
    offset = -interpolateLogF(curve, [1000])[0]!;
  } else {
    const grid = makeLogGrid();
    offset = levelAlignOffset(grid, interpolateLogF(curve, grid), grid.map(() => 0));
  }
  return { freq: curve.freq.slice(), db: curve.db.map((d) => d + offset) };
}

// ---------------------------------------------------------------- érvényesítés

function isFiniteNum(v: unknown): v is number {
  return typeof v === "number" && Number.isFinite(v);
}

function validCurve(v: unknown, minPoints: number): FrCurve | null {
  if (!v || typeof v !== "object") return null;
  const { freq, db } = v as { freq?: unknown; db?: unknown };
  if (!Array.isArray(freq) || !Array.isArray(db) || freq.length !== db.length) return null;
  if (freq.length < minPoints || freq.length > TARGET_MAX_POINTS) return null;
  for (let i = 0; i < freq.length; i++) {
    const f: unknown = freq[i];
    const d: unknown = db[i];
    if (!isFiniteNum(f) || !isFiniteNum(d) || f <= 0) return null;
    if (i > 0 && f <= (freq[i - 1] as number)) return null;
  }
  return { freq: (freq as number[]).slice(), db: (db as number[]).slice() };
}

function validSpec(v: unknown, fallback: ShelfSpec): ShelfSpec | null {
  if (v === undefined) return { ...fallback };
  if (!v || typeof v !== "object") return null;
  const s = v as Partial<ShelfSpec>;
  if (!isFiniteNum(s.gainDb) || !isFiniteNum(s.freqHz) || !isFiniteNum(s.q) || s.freqHz <= 0 || s.q <= 0) return null;
  return { gainDb: s.gainDb, freqHz: s.freqHz, q: s.q };
}

function validComponents(v: unknown): TargetComponents | null {
  if (v === undefined) return neutralComponents();
  if (!v || typeof v !== "object") return null;
  const c = v as Record<string, unknown>;
  const tilt = c.tiltDbPerOct === undefined ? 0 : c.tiltDbPerOct;
  const ref = c.tiltRefHz === undefined ? 1000 : c.tiltRefHz;
  if (!isFiniteNum(tilt) || !isFiniteNum(ref) || ref <= 0) return null;
  const bass = validSpec(c.bassShelf, NEUTRAL_COMPONENTS.bassShelf);
  const treble = validSpec(c.trebleShelf, NEUTRAL_COMPONENTS.trebleShelf);
  if (!bass || !treble) return null;
  const peaksRaw = c.peaks === undefined ? [] : c.peaks;
  if (!Array.isArray(peaksRaw) || peaksRaw.length > 64) return null;
  const peaks: ShelfSpec[] = [];
  for (const p of peaksRaw) {
    const s = validSpec(p, NEUTRAL_COMPONENTS.bassShelf);
    if (!s || p === undefined) return null;
    peaks.push(s);
  }
  return { tiltDbPerOct: tilt, tiltRefHz: ref, bassShelf: bass, trebleShelf: treble, peaks };
}

const str = (v: unknown, max: number): string => (typeof v === "string" ? v.slice(0, max) : "");

function validMeta(v: unknown, now: string): TargetMeta | null {
  if (!v || typeof v !== "object") return null;
  const m = v as Record<string, unknown>;
  const name = str(m.name, 120).trim();
  if (!name) return null;
  const kind = TARGET_KINDS.includes(m.kind as TargetKind) ? (m.kind as TargetKind) : undefined;
  return {
    name,
    author: str(m.author, 120),
    rig: TARGET_RIGS.includes(m.rig as MeasurementRig) ? (m.rig as MeasurementRig) : "unknown",
    form: TARGET_FORMS.includes(m.form as FormFactor) ? (m.form as FormFactor) : "unknown",
    ...(kind ? { kind } : {}),
    description: str(m.description, 4000),
    license: str(m.license, 400),
    source: str(m.source, 400),
    createdAt: str(m.createdAt, 40) || now,
    modifiedAt: str(m.modifiedAt, 40) || now,
  };
}

/**
 * Egy tárbeli vagy fájlbeli célgörbe ellenőrzése. A hiányzó, nem kötelező mezők alapértéket kapnak (így a későbbi,
 * bővített formátum is olvasható marad); hibás értékre null.
 */
export function validateTargetDoc(v: unknown, now = new Date().toISOString()): TargetCurveDoc | null {
  if (!v || typeof v !== "object") return null;
  const o = v as Record<string, unknown>;
  const meta = validMeta(o.meta, now);
  const components = validComponents(o.components);
  if (!meta || !components) return null;
  let base: FrCurve | null = null;
  if (o.base !== null && o.base !== undefined) {
    base = validCurve(o.base, 2);
    if (!base) return null;
  }
  const id = typeof o.id === "string" && o.id.length > 0 && o.id.length <= 64 ? o.id : newTargetId();
  return { id, meta, base, components };
}

// ---------------------------------------------------------------- export

const r2 = (v: number) => Math.round(v * 100) / 100;

/** A saját formátum objektuma: adatlap, alapgörbe, összetevők és a kiszámolt görbe (más programoknak). */
export function targetFileObject(doc: TargetCurveDoc): Record<string, unknown> {
  const curve = targetToCurve(doc);
  return {
    format: TARGET_FILE_FORMAT,
    version: TARGET_FILE_VERSION,
    meta: doc.meta,
    base: doc.base,
    components: doc.components,
    curve: { freq: curve.freq.map(r2), db: curve.db.map((d) => Math.round(d * 1000) / 1000) },
  };
}

export function exportTargetJson(doc: TargetCurveDoc): string {
  return JSON.stringify(targetFileObject(doc), null, 1) + "\n";
}

/** AutoEq-kompatibilis CSV (`frequency,raw`) a kiszámolt görbéből. */
export function exportAutoEqCsv(doc: TargetCurveDoc): string {
  const c = targetToCurve(doc);
  const rows = ["frequency,raw"];
  for (let i = 0; i < c.freq.length; i++) rows.push(`${r2(c.freq[i]!)},${r2(c.db[i]!)}`);
  return rows.join("\n") + "\n";
}

/** Kétoszlopos szöveg (house curve): `Hz dB` soronként, a `*` kezdetű sor megjegyzés. */
export function exportHouseCurve(doc: TargetCurveDoc): string {
  const c = targetToCurve(doc);
  const rows = [`* ${doc.meta.name.replace(/[\r\n]+/g, " ")}`];
  for (let i = 0; i < c.freq.length; i++) rows.push(`${r2(c.freq[i]!)} ${r2(c.db[i]!)}`);
  return rows.join("\n") + "\n";
}

export type TargetExportKind = "json" | "csv" | "txt";

export const TARGET_EXPORT_SUFFIX: Record<TargetExportKind, string> = {
  json: ".aqulify-target.json",
  csv: ".autoeq.csv",
  txt: ".house-curve.txt",
};

/** Biztonságos fájlnév a célgörbe nevéből és a formátum utótagjából. */
export function targetExportFileName(name: string, kind: TargetExportKind): string {
  const stem =
    name
      .replace(/[\\/:*?"<>|\u0000-\u001f]+/g, "_")
      .replace(/\s+/g, " ")
      .trim()
      .replace(/^\.+/, "")
      .slice(0, 80) || "target";
  return stem + TARGET_EXPORT_SUFFIX[kind];
}

export function exportTarget(doc: TargetCurveDoc, kind: TargetExportKind): { fileName: string; text: string } {
  const text = kind === "json" ? exportTargetJson(doc) : kind === "csv" ? exportAutoEqCsv(doc) : exportHouseCurve(doc);
  return { fileName: targetExportFileName(doc.meta.name, kind), text };
}

// ---------------------------------------------------------------- import

export type TargetFileErrorCode =
  | FrParseErrorCode
  | "too_big"
  | "unreadable"
  | "xlsx_unsupported"
  | "bad_json"
  | "wrong_format"
  | "newer_version"
  | "bad_data"
  | "too_many_points";

export interface TargetFileError {
  fileName: string;
  code: TargetFileErrorCode;
  line?: number;
}

export type TargetImportResult = { ok: true; doc: TargetCurveDoc } | { ok: false; error: TargetFileError };

/** A fájlnév törzse a kiterjesztés és a saját exportutótagok nélkül. */
export function targetNameFromFile(fileName: string): string {
  let s = fileName.trim();
  for (const suf of Object.values(TARGET_EXPORT_SUFFIX)) {
    if (s.toLowerCase().endsWith(suf)) return s.slice(0, -suf.length).trim() || s;
  }
  s = s.replace(/\.[^.]*$/, "").trim();
  return s || fileName;
}

/** A saját JSON-formátum beolvasása; hibára `TargetFileError` kódot ad. */
export function parseTargetJson(text: string, fileName: string): TargetImportResult {
  let obj: unknown;
  try {
    obj = JSON.parse(text);
  } catch {
    return { ok: false, error: { fileName, code: "bad_json" } };
  }
  const o = obj as Record<string, unknown> | null;
  if (!o || typeof o !== "object" || o.format !== TARGET_FILE_FORMAT || !isFiniteNum(o.version)) {
    return { ok: false, error: { fileName, code: "wrong_format" } };
  }
  if (o.version > TARGET_FILE_VERSION) return { ok: false, error: { fileName, code: "newer_version" } };
  const base = o.base as { freq?: unknown } | null | undefined;
  if (base && Array.isArray(base.freq) && base.freq.length > TARGET_MAX_POINTS) {
    return { ok: false, error: { fileName, code: "too_many_points" } };
  }
  const doc = validateTargetDoc(o);
  if (!doc) return { ok: false, error: { fileName, code: "bad_data" } };
  // Saját azonosító: a beolvasott görbe sosem írja felül a tár egy meglévő elemét.
  return { ok: true, doc: { ...doc, id: newTargetId() } };
}

/**
 * Célgörbe-fájl szövegéből új célgörbe. A saját JSON-t az adatlapjával együtt olvassa be; az AutoEq CSV-t, a
 * kétoszlopos `Hz dB` szöveget (Squiglink, house curve) a meglévő elemzővel, a választott szintillesztéssel.
 */
export function importTargetText(
  text: string,
  fileName: string,
  align: ImportAlign,
  now = new Date().toISOString()
): TargetImportResult {
  if (text.replace(/^﻿/, "").trimStart().startsWith("{")) return parseTargetJson(text.replace(/^﻿/, ""), fileName);
  let curve: FrCurve;
  try {
    curve = parseFrequencyResponse(text);
  } catch (e) {
    if (e instanceof FrParseError) return { ok: false, error: { fileName, code: e.code, line: e.line } };
    return { ok: false, error: { fileName, code: "unreadable" } };
  }
  if (curve.freq.length > TARGET_MAX_POINTS) return { ok: false, error: { fileName, code: "too_many_points" } };
  const doc = createTargetDoc({ name: targetNameFromFile(fileName), source: fileName }, alignCurve(curve, align), neutralComponents(), now);
  return { ok: true, doc };
}

export async function readTargetFile(file: File, align: ImportAlign): Promise<TargetImportResult> {
  const fileName = file.name;
  if (isXlsxFile(fileName)) return { ok: false, error: { fileName, code: "xlsx_unsupported" } };
  if (file.size > OWN_FILE_MAX_BYTES) return { ok: false, error: { fileName, code: "too_big" } };
  let text: string;
  try {
    text = await file.text();
  } catch {
    return { ok: false, error: { fileName, code: "unreadable" } };
  }
  return importTargetText(text, fileName, align);
}

// ---------------------------------------------------------------- nevek

/** Szabad név: ha már van ilyen (kis- és nagybetűtől függetlenül), sorszámot kap: „név (2)”. */
export function uniqueTargetName(name: string, items: readonly TargetCurveDoc[], exceptId?: string): string {
  const base = name.trim().slice(0, 110) || "target";
  const taken = new Set(items.filter((d) => d.id !== exceptId).map((d) => d.meta.name.trim().toLowerCase()));
  if (!taken.has(base.toLowerCase())) return base;
  for (let n = 2; ; n++) {
    const cand = `${base} (${n})`;
    if (!taken.has(cand.toLowerCase())) return cand;
  }
}

export function nameTaken(name: string, items: readonly TargetCurveDoc[], exceptId?: string): boolean {
  const k = name.trim().toLowerCase();
  return items.some((d) => d.id !== exceptId && d.meta.name.trim().toLowerCase() === k);
}

// ---------------------------------------------------------------- helyi tár

export type LibraryProblem = "newer_version" | "corrupt" | "unavailable";

export interface LibraryLoadResult {
  items: TargetCurveDoc[];
  /** Az olvasható, de hibás elemek eredeti alakja: mentéskor változatlanul visszaíródnak (nem vesznek el). */
  unreadable: unknown[];
  /** Ha igaz, a tár nem írható (újabb változat vagy sérült tár): így a tartalma nem vész el. */
  readOnly: boolean;
  problem: LibraryProblem | null;
}

export type LibrarySaveError = "library_full" | "too_many" | "storage_full" | "unavailable" | "read_only";

export type LibrarySaveResult = { ok: true; chars: number } | { ok: false; error: LibrarySaveError; chars: number };

function storage(): Storage | null {
  try {
    return typeof localStorage !== "undefined" ? localStorage : null;
  } catch {
    return null;
  }
}

export function loadTargetLibrary(st: Storage | null = storage()): LibraryLoadResult {
  if (!st) return { items: [], unreadable: [], readOnly: true, problem: "unavailable" };
  let raw: string | null;
  try {
    raw = st.getItem(TARGET_LIBRARY_KEY);
  } catch {
    return { items: [], unreadable: [], readOnly: true, problem: "unavailable" };
  }
  if (raw === null) return { items: [], unreadable: [], readOnly: false, problem: null };
  let obj: unknown;
  try {
    obj = JSON.parse(raw);
  } catch {
    return { items: [], unreadable: [], readOnly: true, problem: "corrupt" };
  }
  const o = obj as Record<string, unknown> | null;
  if (!o || typeof o !== "object" || o.format !== TARGET_LIBRARY_FORMAT || !isFiniteNum(o.v) || !Array.isArray(o.items)) {
    return { items: [], unreadable: [], readOnly: true, problem: "corrupt" };
  }
  const newer = o.v > TARGET_LIBRARY_VERSION;
  const items: TargetCurveDoc[] = [];
  const unreadable: unknown[] = [];
  const ids = new Set<string>();
  for (const it of o.items as unknown[]) {
    const d = validateTargetDoc(it);
    if (d && !ids.has(d.id)) {
      ids.add(d.id);
      items.push(d);
    } else {
      unreadable.push(it);
    }
  }
  return { items, unreadable, readOnly: newer, problem: newer ? "newer_version" : null };
}

const roundCurve = (c: FrCurve): FrCurve => {
  const freq = c.freq.map((f) => Math.round(f * 1000) / 1000);
  for (let i = 1; i < freq.length; i++) if (freq[i]! <= freq[i - 1]!) return { freq: c.freq.slice(), db: c.db.map((d) => Math.round(d * 1e4) / 1e4) };
  return { freq, db: c.db.map((d) => Math.round(d * 1e4) / 1e4) };
};

export function serializeTargetLibrary(items: readonly TargetCurveDoc[], unreadable: readonly unknown[] = []): string {
  return JSON.stringify({
    format: TARGET_LIBRARY_FORMAT,
    v: TARGET_LIBRARY_VERSION,
    items: [...items.map((d) => ({ ...d, base: d.base ? roundCurve(d.base) : null })), ...unreadable],
  });
}

/** A tár mentése. Ha nem fér el, semmi nem íródik felül, és a hiba oka visszajön. */
export function saveTargetLibrary(
  items: readonly TargetCurveDoc[],
  unreadable: readonly unknown[] = [],
  st: Storage | null = storage(),
  maxChars = TARGET_LIBRARY_MAX_CHARS
): LibrarySaveResult {
  const json = serializeTargetLibrary(items, unreadable);
  const chars = json.length;
  if (items.length + unreadable.length > TARGET_LIBRARY_MAX_ITEMS) return { ok: false, error: "too_many", chars };
  if (chars > maxChars) return { ok: false, error: "library_full", chars };
  if (!st) return { ok: false, error: "unavailable", chars };
  try {
    st.setItem(TARGET_LIBRARY_KEY, json);
    return { ok: true, chars };
  } catch (e) {
    const name = e instanceof Error ? e.name : "";
    const quota = name === "QuotaExceededError" || name === "NS_ERROR_DOM_QUOTA_REACHED" || (e as { code?: number })?.code === 22;
    return { ok: false, error: quota ? "storage_full" : "unavailable", chars };
  }
}
