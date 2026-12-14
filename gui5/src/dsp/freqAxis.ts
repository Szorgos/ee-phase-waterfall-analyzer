/**
 * Közös frekvenciatengely-leképező a Hangzás négy vásznához (J2):
 * EQ-grafikon, modul élő spektrum, Way EQ és 3D/2D vízesés.
 *
 * Választható tartományok:
 * - `"1-24k"` (alapértelmezett, tulajdonosi döntés 2026-12-13): tiszta log 1 Hz–24 kHz
 * - `"20-20k"`: tiszta log 20 Hz–20 kHz
 * - `"0-24k"`: hajlított log (`log1p(f / 10)`), 0–24 kHz (a vízesés eredeti képlete)
 */

export type FreqRangeId = "20-20k" | "1-24k" | "0-24k";

export const DEFAULT_FREQ_RANGE: FreqRangeId = "1-24k";
export const STORAGE_EQ_FREQ_RANGE = "aqulify_eq_freq_range";
export const FREQ_RANGE_OPTIONS: readonly FreqRangeId[] = ["1-24k", "20-20k", "0-24k"] as const;

/** A 0–24 kHz hajlított log skála (és a motor spektrum-tengelyének) konstansai. */
export const FS_WARP_HZ = 10.0;
export const FS_MAX_HZ = 24000.0;
export const FS_WARP_SPAN = Math.log1p(FS_MAX_HZ / FS_WARP_HZ);

const LOG_20 = Math.log10(20);
const LOG_20K = Math.log10(20000);
const LOG_20_20K_SPAN = LOG_20K - LOG_20;
const LOG_24K = Math.log10(24000);

export interface FreqAxis {
  readonly id: FreqRangeId;
  readonly fMin: number;
  readonly fMax: number;
  /** Frekvencia (Hz) → normalizált pozíció u (fMin → 0, fMax → 1; szigorúan monoton) */
  readonly toU: (f: number) => number;
  /** Normalizált pozíció u ∈ [0, 1] → frekvencia (Hz); toF(toU(f)) ≈ f */
  readonly toF: (u: number) => number;
  /** Feliratozott főrács-frekvenciák (Hz) */
  readonly majorTicks: readonly number[];
  /** Felirat nélküli mellékrács-frekvenciák (Hz, évtizedenként 1–9) */
  readonly minorTicks: readonly number[];
}

const MINOR_20_20K: readonly number[] = [
  30, 40, 60, 70, 80, 90,
  300, 400, 600, 700, 800, 900,
  3000, 4000, 6000, 7000, 8000, 9000,
];

const AXIS_MAP: Readonly<Record<FreqRangeId, FreqAxis>> = {
  "20-20k": Object.freeze({
    id: "20-20k",
    fMin: 20,
    fMax: 20000,
    toU: (f: number) => (Math.log10(Math.max(1e-3, f)) - LOG_20) / LOG_20_20K_SPAN,
    toF: (u: number) => Math.pow(10, LOG_20 + u * LOG_20_20K_SPAN),
    majorTicks: [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000],
    minorTicks: MINOR_20_20K,
  }),
  "1-24k": Object.freeze({
    id: "1-24k",
    fMin: 1,
    fMax: 24000,
    toU: (f: number) => Math.log10(Math.max(1e-3, f)) / LOG_24K,
    toF: (u: number) => Math.pow(10, u * LOG_24K),
    majorTicks: [1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 24000],
    minorTicks: [3, 4, 6, 7, 8, 9, ...MINOR_20_20K],
  }),
  "0-24k": Object.freeze({
    id: "0-24k",
    fMin: 0,
    fMax: 24000,
    toU: (f: number) => Math.log1p(Math.max(0, f) / FS_WARP_HZ) / FS_WARP_SPAN,
    toF: (u: number) => FS_WARP_HZ * Math.expm1(Math.max(0, u) * FS_WARP_SPAN),
    majorTicks: [0, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 24000],
    minorTicks: [1, 2, 3, 4, 5, 6, 7, 8, 9, ...MINOR_20_20K],
  }),
};

export function isFreqRangeId(v: unknown): v is FreqRangeId {
  return v === "20-20k" || v === "1-24k" || v === "0-24k";
}

export function loadFreqRange(): FreqRangeId {
  try {
    const raw = localStorage.getItem(STORAGE_EQ_FREQ_RANGE);
    return isFreqRangeId(raw) ? raw : DEFAULT_FREQ_RANGE;
  } catch {
    return DEFAULT_FREQ_RANGE;
  }
}

export function saveFreqRange(range: FreqRangeId): void {
  try {
    localStorage.setItem(STORAGE_EQ_FREQ_RANGE, range);
  } catch {
    // privát mód vagy tárhely-korlát
  }
}

export function makeFreqAxis(range: FreqRangeId = DEFAULT_FREQ_RANGE): FreqAxis {
  return AXIS_MAP[isFreqRangeId(range) ? range : DEFAULT_FREQ_RANGE];
}

export function formatFreqTick(f: number): string {
  if (f >= 1000) {
    const k = f / 1000;
    return Number.isInteger(k) ? `${k}k` : `${k.toFixed(1)}k`;
  }
  return String(f);
}
