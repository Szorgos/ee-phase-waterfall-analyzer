// Utómérés U3d: az inspektor „Ellenőrzés” részének felületi számolásai (tiszta függvények, állapot nélkül).
// A motor számai (RMS, kör, javaslat) változatlanul jelennek meg; itt csak az készül, amit a motor nem ad:
// a sávonkénti eltérés a megjelenített görbékből, a „javult / romlott” szó, és a javaslattáblázat sorai.

import type { MeasurementBand } from "@/ws/protocol";

/** A sávonkénti táblázat oktávsávjainak középfrekvenciái (Hz), a motor RMS-ének 30–500 Hz-es sávjában. */
export const VERIFY_OCTAVE_CENTERS: readonly number[] = [31.5, 63, 125, 250, 500];

/** Az oktávsáv határai: fc / √2 … fc · √2 (egy oktáv szélesség). */
export function octaveBandEdges(fc: number): [number, number] {
  const k = Math.SQRT2;
  return [fc / k, fc * k];
}

/**
 * A cél és a görbe különbségének RMS-e (dB) egy oktávsávban, a rács pontjain egyenlő súllyal (a rács logaritmikus,
 * így ez oktávonként egyenletes). `null`, ha a sávba nem esik érvényes pont.
 */
export function bandResidualRmsDb(
  freqs: readonly number[],
  curve: readonly (number | null)[],
  target: readonly (number | null)[],
  fc: number
): number | null {
  const [lo, hi] = octaveBandEdges(fc);
  let sum = 0;
  let n = 0;
  const len = Math.min(freqs.length, curve.length, target.length);
  for (let i = 0; i < len; i++) {
    const f = freqs[i]!;
    if (f < lo || f > hi) continue;
    const c = curve[i];
    const tg = target[i];
    if (typeof c !== "number" || typeof tg !== "number" || !Number.isFinite(c) || !Number.isFinite(tg)) continue;
    const d = tg - c;
    sum += d * d;
    n++;
  }
  return n > 0 ? Math.sqrt(sum / n) : null;
}

/** Ennél kisebb RMS-változás „nem változott érdemben” (a kerekített kijelzés egy tizedes dB). */
export const VERIFY_TREND_EPS_DB = 0.05;

/**
 * Az eltérés változása a két RMS összevetéséből: „javult” csak akkor, ha a mostani kisebb, „romlott”, ha nagyobb.
 * `d` a változás nagysága (mindig pozitív).
 */
export function verifyTrend(beforeDb: number, nowDb: number): { kind: "better" | "worse" | "same"; d: number } {
  const diff = nowDb - beforeDb;
  if (!Number.isFinite(diff) || Math.abs(diff) < VERIFY_TREND_EPS_DB) return { kind: "same", d: Math.abs(diff) || 0 };
  return diff < 0 ? { kind: "better", d: -diff } : { kind: "worse", d: diff };
}

/** A javaslattáblázat egy sora: a javasolt sáv, és ha volt, a mostani lánc azonos sorszámú sávja. */
export interface RefineRow {
  index: number;
  next: MeasurementBand;
  /** A mostani lánc sávja ugyanezen a helyen; `null`: új sáv (a motor a lánc sávjai után fűzi). */
  cur: MeasurementBand | null;
  changed: boolean;
}

const near = (a: number, b: number, eps: number) => Math.abs(a - b) <= eps;

/**
 * A sorok: a motor a lánc sávjainak sorrendjét megtartja, és az új sávokat a végére fűzi (`refine_eq.hpp`,
 * `res.bands = chainBands`, `push_back`). Változatlan: az erősítés 0,05 dB-en, a frekvencia 0,05 Hz-en, a Q 0,005-ön
 * belül, a típus egyezik.
 */
export function refineRows(next: readonly MeasurementBand[], cur: readonly MeasurementBand[]): RefineRow[] {
  return next.map((b, index) => {
    const c = index < cur.length ? cur[index]! : null;
    const changed =
      c === null ||
      c.type !== b.type ||
      !near(c.gainDb, b.gainDb, 0.05) ||
      !near(c.freq, b.freq, 0.05) ||
      !near(c.q, b.q, 0.005);
    return { index, next: b, cur: c, changed };
  });
}
