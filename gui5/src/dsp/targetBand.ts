/**
 * Célsáv-számítások (J4, J4b – tiszta függvények, a két vászon közös rétege):
 * - frekvenciafüggő tűréssáv (`lo`, `center`, `hi`);
 * - normalizálás (200–4000 Hz, 300–3000 Hz, 500 Hz, 1 kHz) és 1 kHz körüli dőlés;
 * - „várható” görbe: mért + aktív EQ (preamp nélkül), célhoz igazítva;
 * - sávból való kilépés meghatározása és függőleges terjedelem (J1 kiterjesztéshez).
 */
import { compileBands, evalCompiledAt } from "@/dsp/eqMath";
import { interpolateLogF, type FrCurve } from "@/dsp/headphoneTarget";
import type { TargetKind } from "@/dsp/targetLibrary";
import type { EqBandPayload } from "@/ws/protocol";

export type TolerancePreset = "tight" | "normal" | "wide";

/** A felhasználó által választható normalizálási mód (`select-eq-target-norm`). */
export type TargetNormOption = "band" | "1k" | "500";

/** A ténylegesen alkalmazott normalizálás (mérés fajtájától függően feloldva). */
export type ResolvedNormMode = "band_200_4k" | "band_300_3k" | "1k" | "500";

export interface TargetBandCurve {
  freq: number[];
  lo: number[];
  center: number[];
  hi: number[];
  /** A normalizáláshoz hozzáadott eltolás (dB). */
  offsetDb: number;
}

export interface ExcursionSample {
  /** 0, ha a sávon belül van; > 0, ha `hi` fölé lép; < 0, ha `lo` alá lép. */
  deltaDb: number;
  side: "inside" | "above" | "below";
}

export const TOLERANCE_SCALE: Readonly<Record<TolerancePreset, number>> = {
  tight: 0.5,
  normal: 1.0,
  wide: 1.5,
};

/**
 * A tűréssáv félszélessége dB-ben az adott frekvencián (az alterv 4.3 pontja):
 * - fejhallgató/IEM: ±2 dB 1 kHz-ig, log-lineáris átmenet 1–8 kHz között ±3 dB-ig, fölötte ±3 dB;
 * - szoba: ±3 dB 100 Hz alatt, log-lineáris 100–200 Hz, ±2 dB 200–5000 Hz, log-lineáris 5–10 kHz, ±3 dB 10 kHz fölött;
 * - Szűk (×0,5), Normál (×1), Tág (×1,5).
 */
export function toleranceHalfWidthDb(
  freqHz: number,
  kind: TargetKind,
  preset: TolerancePreset = "normal"
): number {
  const f = Math.max(1e-3, freqHz);
  let base: number;
  if (kind === "room") {
    if (f <= 100) base = 3;
    else if (f < 200) base = 3 + (2 - 3) * (Math.log(f / 100) / Math.log(200 / 100));
    else if (f <= 5000) base = 2;
    else if (f < 10000) base = 2 + (3 - 2) * (Math.log(f / 5000) / Math.log(10000 / 5000));
    else base = 3;
  } else {
    if (f <= 1000) base = 2;
    else if (f < 8000) base = 2 + (3 - 2) * (Math.log(f / 1000) / Math.log(8000 / 1000));
    else base = 3;
  }
  return base * TOLERANCE_SCALE[preset];
}

/**
 * A felhasználói beállítás feloldása tényleges normalizálási módra (alterv 4.4):
 * - mérés nélkül a célt 1 kHz-en 0 dB-re igazítjuk;
 * - szobamérésnél a „band” a motor 300–3000 Hz-es átlaga (`measurement_manager.hpp:142`);
 * - fejhallgató/IEM mérésnél a „band” a 200–4000 Hz-es sávátlag (`levelAlignOffset`).
 */
export function resolveNormMode(
  option: TargetNormOption,
  hasMeasurement: boolean,
  kind: TargetKind
): ResolvedNormMode {
  if (!hasMeasurement) return "1k";
  if (option === "1k") return "1k";
  if (option === "500") return "500";
  return kind === "room" ? "band_300_3k" : "band_200_4k";
}

/** A függőleges tengely feliratának i18n-kulcsa a tényleges normalizáláshoz (alterv 2. pont / 6. elem). */
export function yAxisLabelKeyForNorm(mode: ResolvedNormMode, hasMeasurement: boolean): string {
  if (!hasMeasurement) return "eqTarget.yAxisPlain";
  switch (mode) {
    case "1k":
      return "eqTarget.yAxis1k";
    case "500":
      return "eqTarget.yAxis500";
    case "band_300_3k":
      return "eqTarget.yAxisBandRoom";
    case "band_200_4k":
      return "eqTarget.yAxisBandHp";
  }
}

/** A görbe vonatkoztatási szintje (dB) a megadott normalizálási módban. */
export function referenceLevelDb(
  freq: readonly number[],
  db: readonly number[],
  mode: ResolvedNormMode
): number {
  if (freq.length === 0 || freq.length !== db.length) return 0;
  if (mode === "1k" || mode === "500") {
    const refF = mode === "1k" ? 1000 : 500;
    const val = interpolateLogF({ freq: freq as number[], db: db as number[] }, [refF])[0];
    return Number.isFinite(val) ? val! : 0;
  }
  const fLo = mode === "band_300_3k" ? 300 : 200;
  const fHi = mode === "band_300_3k" ? 3000 : 4000;
  let sum = 0;
  let n = 0;
  for (let i = 0; i < freq.length; i++) {
    const f = freq[i]!;
    if (f >= fLo && f <= fHi && Number.isFinite(db[i])) {
      sum += db[i]!;
      n++;
    }
  }
  if (n > 0) return sum / n;
  // Tartalék, ha a rács ritka és egyetlen pont sem esik a sávba: 1 kHz-es interpoláció
  const fallback = interpolateLogF({ freq: freq as number[], db: db as number[] }, [1000])[0];
  return Number.isFinite(fallback) ? fallback! : 0;
}

/** Görbe eltolása úgy, hogy a választott vonatkoztatási ponton / sávátlagon 0 dB legyen. */
export function normalizeCurveDb(
  freq: readonly number[],
  db: readonly number[],
  mode: ResolvedNormMode
): { db: number[]; offsetDb: number } {
  const ref = referenceLevelDb(freq, db, mode);
  const offsetDb = -ref;
  return {
    db: db.map((v) => v + offsetDb),
    offsetDb,
  };
}

/** Dőlés alkalmazása 1 kHz körül (dB/oktáv; pozitív: magasba emel, negatív: melegebb/lejtő). */
export function applyTiltDb(
  freq: readonly number[],
  db: readonly number[],
  tiltDbPerOct: number,
  refHz = 1000
): number[] {
  if (!Number.isFinite(tiltDbPerOct) || Math.abs(tiltDbPerOct) < 1e-9) {
    return db.slice();
  }
  return db.map((v, i) => {
    const f = Math.max(0.5, freq[i]!);
    return v + tiltDbPerOct * Math.log2(f / refHz);
  });
}

export interface BuildTargetBandInput {
  freq: readonly number[];
  rawCenterDb: readonly number[];
  kind: TargetKind;
  tolerance: TolerancePreset;
  norm: ResolvedNormMode;
  tiltDbPerOct?: number;
  /** Opcionális saját alsó/felső határ (ha egy letöltött cél saját határt adna, az nyer). */
  customLoDb?: readonly number[];
  customHiDb?: readonly number[];
}

/** Teljes célsáv (`lo`, `center`, `hi`) előállítása normalizálással és 1 kHz körüli dőléssel. */
export function buildTargetBand(input: BuildTargetBandInput): TargetBandCurve {
  const tilt = input.tiltDbPerOct ?? 0;
  const { db: normCenter, offsetDb } = normalizeCurveDb(input.freq, input.rawCenterDb, input.norm);
  const center = applyTiltDb(input.freq, normCenter, tilt, 1000);

  const hasCustom =
    input.customLoDb &&
    input.customHiDb &&
    input.customLoDb.length === input.freq.length &&
    input.customHiDb.length === input.freq.length;

  const lo = new Array<number>(input.freq.length);
  const hi = new Array<number>(input.freq.length);
  for (let i = 0; i < input.freq.length; i++) {
    const f = input.freq[i]!;
    if (hasCustom) {
      const tiltVal = Math.abs(tilt) < 1e-9 ? 0 : tilt * Math.log2(Math.max(0.5, f) / 1000);
      lo[i] = input.customLoDb![i]! + offsetDb + tiltVal;
      hi[i] = input.customHiDb![i]! + offsetDb + tiltVal;
    } else {
      const w = toleranceHalfWidthDb(f, input.kind, input.tolerance);
      lo[i] = center[i]! - w;
      hi[i] = center[i]! + w;
    }
  }

  return {
    freq: input.freq.slice(),
    lo,
    center,
    hi,
    offsetDb,
  };
}

export interface ExpectedCurveInput {
  grid: readonly number[];
  measurement: FrCurve;
  /** Az aktív csatorna EQ-sávjai (preamp nélkül, mert a normalizálás eltüntetné). */
  bands: readonly EqBandPayload[];
  sampleRate: number;
  norm: ResolvedNormMode;
  /** Ha kikapcsolt az EQ, a várható görbe maga a mért görbe (EQ = 0 dB). */
  eqEnabled?: boolean;
  /** G3e: további korrekció dB-ben (a konvolúciós szűrő számított nagyságmenete); a rácsra interpolálva adódik hozzá. */
  extra?: FrCurve | null;
}

/**
 * „Várható” görbe (alterv 4.5): `V(f) = M(f) + EQ(f)` (preamp nélkül),
 * majd normalizálás ugyanazzal a `norm` vonatkoztatási ponttal, mint a cél.
 */
export function computeExpectedCurve(input: ExpectedCurveInput): {
  freq: number[];
  measuredNormDb: number[];
  expectedDb: number[];
  eqDb: number[];
} {
  const mAtGrid = interpolateLogF(input.measurement, input.grid);
  const compiled = input.eqEnabled === false ? [] : compileBands(input.bands, input.sampleRate);
  const extraAtGrid = input.extra ? interpolateLogF(input.extra, input.grid) : null;
  const nyquist = input.sampleRate / 2;

  const eqDb = new Array<number>(input.grid.length);
  const rawExpected = new Array<number>(input.grid.length);
  for (let i = 0; i < input.grid.length; i++) {
    const f = input.grid[i]!;
    const fEval = Math.min(nyquist * 0.999, Math.max(0.5, f));
    const e = compiled.length > 0 ? evalCompiledAt(compiled, fEval, input.sampleRate).magDb : 0;
    eqDb[i] = e;
    rawExpected[i] = mAtGrid[i]! + e + (extraAtGrid ? extraAtGrid[i]! : 0);
  }

  const { db: expectedDb } = normalizeCurveDb(input.grid, rawExpected, input.norm);
  const { db: measuredNormDb } = normalizeCurveDb(input.grid, mAtGrid, input.norm);

  return {
    freq: input.grid.slice(),
    measuredNormDb,
    expectedDb,
    eqDb,
  };
}

/**
 * Sávból való kilépés kiszámítása pontonként:
 * `expected > hi` → pozitív eltérés (`above`); `expected < lo` → negatív eltérés (`below`); különben 0 (`inside`).
 */
export function evaluateBandExcursions(
  expectedDb: readonly number[],
  lo: readonly number[],
  hi: readonly number[]
): ExcursionSample[] {
  const n = Math.min(expectedDb.length, lo.length, hi.length);
  const out = new Array<ExcursionSample>(n);
  for (let i = 0; i < n; i++) {
    const v = expectedDb[i]!;
    const l = lo[i]!;
    const h = hi[i]!;
    if (v > h) out[i] = { deltaDb: v - h, side: "above" };
    else if (v < l) out[i] = { deltaDb: v - l, side: "below" };
    else out[i] = { deltaDb: 0, side: "inside" };
  }
  return out;
}

/**
 * A látható célsávok és (ha van) a várható görbe függőleges terjedelme [lo, hi] a megadott frekvenciaablakban.
 * A J1 skálaigazítás (`fitEqView` és `EqSpectrumCanvas`) használja az `eqView.ts` módosítása nélkül.
 */
export function targetOverlayExtent(
  bands: readonly Pick<TargetBandCurve, "freq" | "lo" | "hi">[],
  expected: { freq: readonly number[]; db: readonly number[] } | null,
  fMin: number,
  fMax: number,
  nyquist: number
): { lo: number; hi: number } | null {
  let lo = Infinity;
  let hi = -Infinity;
  const hiLim = Math.min(fMax, nyquist);

  for (const b of bands) {
    for (let i = 0; i < b.freq.length; i++) {
      const f = b.freq[i]!;
      if (f < fMin || f > hiLim) continue;
      const l = b.lo[i]!;
      const h = b.hi[i]!;
      if (Number.isFinite(l) && l < lo) lo = l;
      if (Number.isFinite(h) && h > hi) hi = h;
    }
  }

  if (expected) {
    for (let i = 0; i < expected.freq.length; i++) {
      const f = expected.freq[i]!;
      if (f < fMin || f > hiLim) continue;
      const v = expected.db[i]!;
      if (Number.isFinite(v)) {
        if (v < lo) lo = v;
        if (v > hi) hi = v;
      }
    }
  }

  if (!Number.isFinite(lo) || !Number.isFinite(hi)) return null;
  return { lo, hi };
}
