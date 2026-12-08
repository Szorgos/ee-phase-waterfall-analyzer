/**
 * Fejhallgató / IEM célgörbe-számoló (felület nélkül).
 *
 * - Elemzők: AutoEq `results` CSV (`raw` oszlop), AutoEq célgörbe-CSV (`frequency,raw`), általános 2 oszlopos
 *   `Hz dB` szöveg (pl. Squiglink `L.txt` / `R.txt`, mérőprogram szöveges exportja). Hibás bemenetre `FrParseError`-t dob.
 * - Log-rács 20 Hz – 20 kHz, interpoláció log-f szerint, változó szélességű (oktávtört) simítás.
 * - Összetett cél: alapgörbe (vagy lapos) + dőlés (dB/okt, f_ref = 1 kHz) + mély- és magaspolc. A polcok az EQ saját
 *   szűrőmodelljével (`eqMath.ts`, APO DR mód) számolódnak, ugyanazon a mintavételi frekvencián.
 * - Szintillesztés: legkisebb négyzetes állandó eltolás 200 Hz – 4 kHz között.
 *
 * Harmadik féltől származó görbe vagy mérés NEM része a kódnak: csak a lapos görbe és a dőlés/polc képlet beépített.
 */
import { compileBands, evalCompiledAt } from "@/dsp/eqMath";
import type { EqBandPayload } from "@/ws/protocol";

/** Frekvenciamenet: növekvő, egyedi frekvenciák (Hz) és a hozzájuk tartozó szint (dB). */
export interface FrCurve {
  freq: number[];
  db: number[];
}

export type FrParseErrorCode =
  | "empty" // üres vagy csak megjegyzést tartalmazó szöveg
  | "no_raw_column" // CSV fejléc van, de nincs benne `frequency` vagy `raw` oszlop
  | "bad_value" // nem szám, nem véges, vagy nem pozitív frekvencia egy adatsorban
  | "too_few_points"; // kevesebb, mint MIN_FR_POINTS különböző frekvencia

export class FrParseError extends Error {
  readonly code: FrParseErrorCode;
  readonly line: number | undefined;
  constructor(code: FrParseErrorCode, message: string, line?: number) {
    super(message);
    this.name = "FrParseError";
    this.code = code;
    this.line = line;
  }
}

/** Ennél kevesebb különböző frekvenciájú pontból nem számolunk korrekciót. */
export const MIN_FR_POINTS = 10;

/** A felhasználói sávszámítás és a megjelenítés frekvenciatartománya. */
export const FR_GRID_MIN_HZ = 20;
export const FR_GRID_MAX_HZ = 20000;

/** A DSP-szűrők rögzített módja a fejhallgató-korrekcióhoz: APO (DR), ahogy az AutoEq-import is. */
export const HP_EQ_FILTER_MODE = 6;
const TYPE_HI_SHELF = 3;
const TYPE_LO_SHELF = 5;

const NUM_RE = /^[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?$/;

function isCommentLine(line: string): boolean {
  return /^(?:\*|#|\/\/|;)/.test(line);
}

/** Pontok rendezése és az azonos frekvenciák összevonása (átlag). */
function finalizeCurve(pairs: Array<[number, number]>): FrCurve {
  pairs.sort((a, b) => a[0] - b[0]);
  const freq: number[] = [];
  const db: number[] = [];
  let i = 0;
  while (i < pairs.length) {
    const f = pairs[i]![0];
    let sum = 0;
    let n = 0;
    while (i < pairs.length && pairs[i]![0] === f) {
      sum += pairs[i]![1];
      n++;
      i++;
    }
    freq.push(f);
    db.push(sum / n);
  }
  if (freq.length < MIN_FR_POINTS) {
    throw new FrParseError(
      "too_few_points",
      `Túl kevés mérési pont: ${freq.length} (legalább ${MIN_FR_POINTS} kell)`
    );
  }
  return { freq, db };
}

function parsePair(fRaw: string | undefined, dRaw: string | undefined, lineNo: number): [number, number] {
  const fs = (fRaw ?? "").trim();
  const ds = (dRaw ?? "").trim();
  if (!NUM_RE.test(fs) || !NUM_RE.test(ds)) {
    throw new FrParseError("bad_value", `Hibás számérték a(z) ${lineNo}. sorban`, lineNo);
  }
  const f = Number(fs);
  const d = Number(ds);
  if (!Number.isFinite(f) || !Number.isFinite(d) || f <= 0) {
    throw new FrParseError("bad_value", `Hibás frekvencia vagy szint a(z) ${lineNo}. sorban`, lineNo);
  }
  return [f, d];
}

/**
 * AutoEq CSV (mérés: `results/.../<név>.csv`, célgörbe: `targets/<név>.csv`). A fejlécben kötelező a `frequency` és a
 * `raw` oszlop; a többi oszlop (smoothed, error, target …) nem számít.
 */
export function parseAutoEqCsv(text: string): FrCurve {
  const lines = text.replace(/^﻿/, "").split(/\r?\n/);
  let headerIdx = -1;
  for (let i = 0; i < lines.length; i++) {
    const t = lines[i]!.trim();
    if (t === "" || isCommentLine(t)) continue;
    headerIdx = i;
    break;
  }
  if (headerIdx < 0) throw new FrParseError("empty", "Üres CSV");
  const header = lines[headerIdx]!.split(",").map((s) => s.trim().toLowerCase());
  const fCol = header.indexOf("frequency");
  const rCol = header.indexOf("raw");
  if (fCol < 0 || rCol < 0) {
    throw new FrParseError(
      "no_raw_column",
      "A CSV fejlécében nincs `frequency` és `raw` oszlop",
      headerIdx + 1
    );
  }
  const pairs: Array<[number, number]> = [];
  for (let i = headerIdx + 1; i < lines.length; i++) {
    const t = lines[i]!.trim();
    if (t === "" || isCommentLine(t)) continue;
    const cols = t.split(",");
    pairs.push(parsePair(cols[fCol], cols[rCol], i + 1));
  }
  if (pairs.length === 0) throw new FrParseError("empty", "A CSV-ben nincs adatsor");
  return finalizeCurve(pairs);
}

/**
 * Általános 2 (vagy több) oszlopos `Hz dB [fázis …]` szöveg: Squiglink `L.txt` / `R.txt`, mérőprogram szöveges exportja.
 * Elválasztó: szóköz, tabulátor, vessző vagy pontosvessző. Ha az elválasztó tabulátor vagy pontosvessző, a tizedesvessző
 * is elfogadott. A `*`, `#`, `//`, `;` kezdetű sorok megjegyzések; az első adatsor előtti nem numerikus sorok
 * (fejléc) kimaradnak. Az első adatsor után a nem numerikus sor hiba.
 */
export function parseTwoColumnFr(text: string): FrCurve {
  const lines = text.replace(/^﻿/, "").split(/\r?\n/);
  const pairs: Array<[number, number]> = [];
  let anyContent = false;
  for (let i = 0; i < lines.length; i++) {
    const t = lines[i]!.trim();
    if (t === "" || isCommentLine(t)) continue;
    anyContent = true;
    let cols: string[];
    if (/[\t;]/.test(t)) {
      cols = t
        .split(/[\t;]+/)
        .map((s) => s.trim().replace(",", "."))
        .filter((s) => s !== "");
    } else {
      cols = t.split(/[\s,]+/).filter((s) => s !== "");
    }
    const looksNumeric = cols.length >= 2 && NUM_RE.test(cols[0]!) && NUM_RE.test(cols[1]!);
    if (!looksNumeric) {
      if (pairs.length === 0) continue; // fejléc az adatok előtt
      throw new FrParseError("bad_value", `Hibás adatsor a(z) ${i + 1}. sorban`, i + 1);
    }
    pairs.push(parsePair(cols[0], cols[1], i + 1));
  }
  if (!anyContent || pairs.length === 0) {
    throw new FrParseError("empty", "A fájlban nincs `Hz dB` adatsor");
  }
  return finalizeCurve(pairs);
}

/**
 * Automatikus választás: ha az első nem üres sor `frequency` szóval kezdődő CSV-fejléc, AutoEq CSV, különben
 * általános 2 oszlopos szöveg.
 */
export function parseFrequencyResponse(text: string): FrCurve {
  const first = text
    .replace(/^﻿/, "")
    .split(/\r?\n/)
    .map((l) => l.trim())
    .find((l) => l !== "" && !isCommentLine(l));
  if (first !== undefined && /^frequency\s*,/i.test(first)) return parseAutoEqCsv(text);
  return parseTwoColumnFr(text);
}

// ---------------------------------------------------------------- log-rács, interpoláció, simítás

/** Logaritmikus rács `fMin`–`fMax` között, oktávonként `pointsPerOctave` ponttal (a végpontok benne vannak). */
export function makeLogGrid(
  fMin = FR_GRID_MIN_HZ,
  fMax = FR_GRID_MAX_HZ,
  pointsPerOctave = 24
): number[] {
  if (!(fMin > 0) || !(fMax > fMin) || !(pointsPerOctave > 0)) {
    throw new RangeError("Hibás rácsparaméter");
  }
  const octaves = Math.log2(fMax / fMin);
  const n = Math.max(2, Math.ceil(octaves * pointsPerOctave) + 1);
  const out: number[] = [];
  for (let i = 0; i < n; i++) out.push(fMin * Math.pow(fMax / fMin, i / (n - 1)));
  return out;
}

/**
 * Görbe kiolvasása a rács pontjain: lineáris interpoláció log-f szerint; a mért tartományon kívül a szélső érték
 * marad (állandó kiterjesztés).
 */
export function interpolateLogF(curve: FrCurve, grid: readonly number[]): number[] {
  const { freq, db } = curve;
  const n = freq.length;
  if (n === 0) throw new RangeError("Üres görbe");
  const out: number[] = new Array(grid.length);
  let j = 0;
  for (let i = 0; i < grid.length; i++) {
    const f = grid[i]!;
    if (f <= freq[0]!) {
      out[i] = db[0]!;
      continue;
    }
    if (f >= freq[n - 1]!) {
      out[i] = db[n - 1]!;
      continue;
    }
    if (freq[j]! > f) j = 0;
    while (j < n - 2 && freq[j + 1]! < f) j++;
    const f0 = freq[j]!;
    const f1 = freq[j + 1]!;
    const t = Math.log(f / f0) / Math.log(f1 / f0);
    out[i] = db[j]! + (db[j + 1]! - db[j]!) * t;
  }
  return out;
}

export interface SmoothingOptions {
  /** Ablakszélesség oktávban a mélyben (alapértelmezés 1/12). */
  lowOctaves: number;
  /** Ablakszélesség oktávban a magasban (alapértelmezés 1/3). */
  highOctaves: number;
  /** Az átmenet kezdete (Hz): eddig `lowOctaves`. */
  transitionStartHz: number;
  /** Az átmenet vége (Hz): innen `highOctaves`. Közte log-f szerint lineáris átmenet. */
  transitionEndHz: number;
}

export const DEFAULT_SMOOTHING: SmoothingOptions = {
  lowOctaves: 1 / 12,
  highOctaves: 1 / 3,
  transitionStartHz: 1000,
  transitionEndHz: 8000,
};

/** Az adott frekvencián érvényes simítási szélesség (oktáv). */
export function smoothingWidthAt(f: number, o: SmoothingOptions = DEFAULT_SMOOTHING): number {
  if (f <= o.transitionStartHz) return o.lowOctaves;
  if (f >= o.transitionEndHz) return o.highOctaves;
  const t = Math.log(f / o.transitionStartHz) / Math.log(o.transitionEndHz / o.transitionStartHz);
  return o.lowOctaves + (o.highOctaves - o.lowOctaves) * t;
}

/**
 * Változó szélességű, log-f szerinti téglalapablakos átlag (dB-ben) egy log-rácson. A rács szélén az ablak a rácson
 * belüli pontokra szűkül.
 */
export function smoothVariableOctave(
  grid: readonly number[],
  db: readonly number[],
  opts: Partial<SmoothingOptions> = {}
): number[] {
  if (grid.length !== db.length) throw new RangeError("A rács és az értékek hossza eltér");
  const o: SmoothingOptions = { ...DEFAULT_SMOOTHING, ...opts };
  const n = grid.length;
  const lg = grid.map((f) => Math.log2(f));
  const prefix = new Float64Array(n + 1);
  for (let i = 0; i < n; i++) prefix[i + 1] = prefix[i]! + db[i]!;
  const out: number[] = new Array(n);
  let lo = 0;
  let hi = 0;
  for (let i = 0; i < n; i++) {
    const half = smoothingWidthAt(grid[i]!, o) / 2;
    const a = lg[i]! - half;
    const b = lg[i]! + half;
    // A félszélesség monoton nő, ezért a határok csak előre mozdulnak (lo-nál nem feltétlenül, ezért újrakeresés).
    while (lo > 0 && lg[lo - 1]! >= a) lo--;
    while (lo < i && lg[lo]! < a) lo++;
    if (hi < i) hi = i;
    while (hi < n - 1 && lg[hi + 1]! <= b) hi++;
    out[i] = (prefix[hi + 1]! - prefix[lo]!) / (hi - lo + 1);
  }
  return out;
}

// ---------------------------------------------------------------- összetett cél

export interface ShelfSpec {
  gainDb: number;
  freqHz: number;
  q: number;
}

export interface CompositeTargetOptions {
  /** Dőlés dB/oktávban, 1 kHz-en 0 dB (pozitív: világosabb). */
  tiltDbPerOct: number;
  tiltRefHz: number;
  bassShelf: ShelfSpec;
  trebleShelf: ShelfSpec;
  /** Csúcsszűrők (a célgörbe-szerkesztő összetevői); ugyanazzal az `eqMath`-modellel, mint a polcok. */
  peaks: ShelfSpec[];
  /** Az EQ mintavételi frekvenciája: a polcok `eqMath` válasza ezen számolódik. */
  sampleRate: number;
}

export const DEFAULT_COMPOSITE: CompositeTargetOptions = {
  tiltDbPerOct: 0,
  tiltRefHz: 1000,
  bassShelf: { gainDb: 0, freqHz: 105, q: 0.7 },
  trebleShelf: { gainDb: 0, freqHz: 10000, q: 0.7 },
  peaks: [],
  sampleRate: 48000,
};

const TYPE_PEAK = 1;

/** Egy csúcsszűrő EQ-sávként (APO DR mód, mint a polcok). */
export function peakBand(s: ShelfSpec): EqBandPayload {
  return { type: TYPE_PEAK, mode: HP_EQ_FILTER_MODE, slope: 0, freq: s.freqHz, gain: s.gainDb, q: s.q, width: 4 };
}

/** Egy polc EQ-sávként (APO DR mód, mint az import). */
export function shelfBand(kind: "low" | "high", s: ShelfSpec): EqBandPayload {
  return {
    type: kind === "low" ? TYPE_LO_SHELF : TYPE_HI_SHELF,
    mode: HP_EQ_FILTER_MODE,
    slope: 0,
    freq: s.freqHz,
    gain: s.gainDb,
    q: s.q,
    width: 4,
  };
}

/**
 * Összetett cél a rács pontjain: alapgörbe (null = lapos 0 dB) + dőlés + mély- és magaspolc (az EQ szűrőmodelljével).
 */
export function buildCompositeTarget(
  grid: readonly number[],
  base: FrCurve | null,
  opts: Partial<CompositeTargetOptions> = {}
): number[] {
  const o: CompositeTargetOptions = {
    ...DEFAULT_COMPOSITE,
    ...opts,
    bassShelf: { ...DEFAULT_COMPOSITE.bassShelf, ...opts.bassShelf },
    trebleShelf: { ...DEFAULT_COMPOSITE.trebleShelf, ...opts.trebleShelf },
  };
  const baseDb = base ? interpolateLogF(base, grid) : grid.map(() => 0);
  const shelves: EqBandPayload[] = [];
  if (o.bassShelf.gainDb !== 0) shelves.push(shelfBand("low", o.bassShelf));
  if (o.trebleShelf.gainDb !== 0) shelves.push(shelfBand("high", o.trebleShelf));
  for (const p of o.peaks) if (p.gainDb !== 0) shelves.push(peakBand(p));
  const compiled = compileBands(shelves, o.sampleRate);
  return grid.map((f, i) => {
    const tilt = o.tiltDbPerOct * Math.log2(f / o.tiltRefHz);
    const shelf = compiled.length > 0 ? evalCompiledAt(compiled, f, o.sampleRate).magDb : 0;
    return baseDb[i]! + tilt + shelf;
  });
}

// ---------------------------------------------------------------- szintillesztés

export const LEVEL_ALIGN_MIN_HZ = 200;
export const LEVEL_ALIGN_MAX_HZ = 4000;

/**
 * Az az állandó eltolás (dB), amit a mérésre adva a mérés legkisebb négyzetes értelemben a célhoz illeszkedik
 * `fLo`–`fHi` között (= a különbség átlaga a rácspontokon).
 */
export function levelAlignOffset(
  grid: readonly number[],
  measurementDb: readonly number[],
  targetDb: readonly number[],
  fLo = LEVEL_ALIGN_MIN_HZ,
  fHi = LEVEL_ALIGN_MAX_HZ
): number {
  let sum = 0;
  let n = 0;
  for (let i = 0; i < grid.length; i++) {
    const f = grid[i]!;
    if (f < fLo || f > fHi) continue;
    sum += targetDb[i]! - measurementDb[i]!;
    n++;
  }
  if (n === 0) throw new RangeError("A szintillesztési sávban nincs rácspont");
  return sum / n;
}
