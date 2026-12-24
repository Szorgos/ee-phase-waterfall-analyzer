// Ajánlott lecsengés: a mért utózengési idők viszonyítása.
//
// Stúdió: EBU Tech 3276 (1998) 2.3. pont és 1. ábra, ITU-R BS.1116-3 (2015) 8.2.3.1. pont és 1. ábra: a 200 Hz – 4 kHz-es
// átlag célértéke Tm = 0,25 · (V / 100 m³)^(1/3) s, 0,2 és 0,4 s között, frekvenciánként adott tűréssel (4 kHz fölött
// az ITU tágabb tűrésével).
// Otthon: 0,2 s (az EBU alsó határa) és 0,5 s (F. Toole, Acoustics Today, 2013 tavasz: beszédérthetőség) között.

import type { AnalysisAcousticsResult, AnalysisBand } from "@/ws/protocol";

export type DecayRef = "home" | "studio";

/** Az átlag sávja; ez alatt kis szobában egy-egy hang zeng, ezért ott az átlagból nem ítélünk. */
export const DECAY_AVG_HZ: readonly [number, number] = [200, 4000];
export const HOME_DECAY_S: readonly [number, number] = [0.2, 0.5];
/** A megadható szobatérfogat (m³). */
export const ROOM_VOLUME_M3: readonly [number, number] = [10, 1000];
/** Az átlaghoz a sávok ekkora részében kell mérhető lecsengés; kevesebbnél nincs ítélet. */
const MIN_VALID_SHARE = 2 / 3;
/** Ekkora ugrásnál szólunk: a szomszédos sávok közt az EBU szerint megengedett 0,05 s, és a hosszabb 25%-a felett. */
const JUMP_S = 0.05;
const JUMP_SHARE = 0.25;

const round2 = (v: number) => Math.round(v * 100) / 100;

/** A stúdióajánlás átlagának tartománya (EBU Tech 3276: 0,2 < Tm < 0,4 s). */
export const STUDIO_DECAY_S: readonly [number, number] = [0.2, 0.4];

const studioFormula = (volume: number) => 0.25 * Math.cbrt(volume / 100);

/** A stúdióajánlás célértéke (s) a szoba térfogatából (m³), az ajánlás tartományára szorítva. */
export function studioDecay(volume: number): number {
  return Math.min(STUDIO_DECAY_S[1], Math.max(STUDIO_DECAY_S[0], studioFormula(volume)));
}

/** Kis szoba (kb. 51 m³ alatt): a képlet a legrövidebb ajánlott időnél rövidebbet adna. */
export const studioAtShortest = (volume: number) => studioFormula(volume) < STUDIO_DECAY_S[0];

/** A stúdióajánlás határai egy frekvencián; `lo: null` = alsó határ nincs. A 63 Hz – 8 kHz-es sávon kívül `null`. */
export function studioLimits(f: number, tm: number): { lo: number | null; hi: number } | null {
  if (!(f >= 63) || f > 8000) return null;
  if (f > 4000) return { lo: tm - 0.1, hi: tm + 0.1 };
  const up = f >= 200 ? 0.05 : 0.3 - 0.25 * (Math.log(f / 63) / Math.log(200 / 63));
  return { lo: f >= 100 ? tm - 0.05 : null, hi: tm + up };
}

/** A sáv lecsengése (s): T30, és ahol az nem mérhető, T20. */
export function bandDecay(b: Pick<AnalysisBand, "t20" | "t30">): number | null {
  for (const d of [b.t30, b.t20]) if (d.status === "ok" && d.s !== null && Number.isFinite(d.s)) return d.s;
  return null;
}

export type HomeVerdict = "dry" | "pleasant" | "lively" | "echo";

export function homeVerdict(avg: number): HomeVerdict {
  const s = round2(avg);
  return s < 0.2 ? "dry" : s <= 0.4 ? "pleasant" : s <= 0.5 ? "lively" : "echo";
}

export interface DecayAdvice {
  /** A sávok lecsengése (Hz → s); `null`, ahol nem mérhető. */
  bands: Array<{ f: number; s: number | null }>;
  /** A 200 Hz – 4 kHz-es sávok átlaga, két tizedesre; `null`, ha túl kevés sáv mérhető. */
  avg: number | null;
  /** Ha két szomszédos sáv közt feltűnő az ugrás: a legnagyobb ugrás melletti csúcs (Hz). */
  jumpAt: number | null;
}

export function decayAdvice(res: Pick<AnalysisAcousticsResult, "items">): DecayAdvice {
  const bands = res.items.flatMap((b) => (b.fc === null ? [] : [{ f: b.fc, s: bandDecay(b) }]));
  const mid = bands.filter((b) => b.f >= DECAY_AVG_HZ[0] && b.f <= DECAY_AVG_HZ[1]);
  const valid = mid.flatMap((b) => (b.s === null ? [] : [b.s]));
  const avg =
    valid.length > 0 && valid.length >= mid.length * MIN_VALID_SHARE
      ? round2(valid.reduce((a, b) => a + b, 0) / valid.length)
      : null;
  let peak = -1;
  let worst = 0;
  for (let i = 1; i < bands.length; i++) {
    const [a, b] = [bands[i - 1]!, bands[i]!];
    if (a.s === null || b.s === null) continue;
    const diff = Math.abs(a.s - b.s);
    if (diff <= JUMP_S || diff <= JUMP_SHARE * Math.max(a.s, b.s) || diff <= worst) continue;
    worst = diff;
    // Az ugrás hosszabb oldaláról tovább a csúcsig, hogy a leghosszabban zengő sávot nevezzük meg
    const step = a.s > b.s ? -1 : 1;
    peak = a.s > b.s ? i - 1 : i;
    while ((bands[peak + step]?.s ?? 0) > bands[peak]!.s!) peak += step;
  }
  return { bands, avg, jumpAt: bands[peak]?.f ?? null };
}

export interface StudioCheck {
  avg: "within" | "longer" | "shorter" | null;
  /** A tűrésen kívüli sávok (Hz), az egymás mellettiek összevonva: `[első, utolsó]`. */
  outside: Array<[number, number]>;
}

/** A stúdióajánláshoz mért eredmény. */
export function studioCheck(a: DecayAdvice, tm: number): StudioCheck {
  const outside: Array<[number, number]> = [];
  let open = false;
  for (const { f, s } of a.bands) {
    const l = studioLimits(f, tm);
    const v = s === null ? null : round2(s);
    const out = v !== null && l !== null && (v > round2(l.hi) || (l.lo !== null && v < round2(l.lo)));
    if (out && open) outside[outside.length - 1]![1] = f;
    else if (out) outside.push([f, f]);
    open = out;
  }
  if (a.avg === null) return { avg: null, outside };
  // Az átlag az ajánlás tartománya alá a tűréssel sem mehet, különben a „Nagyon száraz” szoba itt megfelelne
  const lo = round2(Math.max(STUDIO_DECAY_S[0], tm - 0.05));
  const hi = round2(tm + 0.05);
  return { avg: a.avg > hi ? "longer" : a.avg < lo ? "shorter" : "within", outside };
}

/** Az ajánlott sáv felső és alsó éle a rajzhoz ([Hz, s] pontok); az alsó határ nélküli részen az alja 0. */
export function referenceBand(tm: number | null): { upper: Array<[number, number]>; lower: Array<[number, number]> } {
  if (tm === null) {
    const [f0, f1] = DECAY_AVG_HZ;
    const [lo, hi] = HOME_DECAY_S;
    return { upper: [[f0, hi], [f1, hi]], lower: [[f0, lo], [f1, lo]] };
  }
  return {
    upper: [[63, tm + 0.3], [200, tm + 0.05], [4000, tm + 0.05], [4000, tm + 0.1], [8000, tm + 0.1]],
    lower: [[63, 0], [100, 0], [100, tm - 0.05], [4000, tm - 0.05], [4000, tm - 0.1], [8000, tm - 0.1]],
  };
}
