// S10-M3: a „Közös fázissimítás” blokk felületi része (terv S10 5.1/M3, 6.1/1b–1e, 4.2).
//
// Ez a modul a felhasználó SAJÁT beállítását értékeli ki a mért közös csoportkésésen. Szűrőértéket nem számol, nem
// ajánl, nem keres és nem illeszt (US9191766B2 1. igénypont: iteratív csoportkésés-hibanorma-minimalizálás). Ami
// innen kimegy:
//  - az előnézet: a mért görbe + a beírt all-pass szakaszok csoportkésése (ugyanaz az RBJ-képlet, mint a motorban,
//    `include/phase_smooth.hpp`);
//  - a segédvonal: a sáv MÉRT csúcsa (mérési jelölés, a beírt értékektől független; nem célgörbe és nem korlát);
//  - a völgyadatok: a motor `correctable` sávjaiból (középfrekvencia, mélység ms-ban, szélesség oktávban);
//  - figyelmeztetéskódok: csak a hiba FAJTÁJA; irány, lépés vagy érték soha.

import type { AnalysisExcessCommonResult } from "@/ws/protocol";

/** A motor képessége (`state.caps`), `include/ws_bridge.hpp`. */
export const PHASE_SMOOTH_CAP = "phase_smooth";

/** A motor határai (`include/param_block.hpp`, v18): a felület ugyanezekre vág. */
export const PS_LIMITS = {
  maxSections: 4,
  f0Min: 30,
  f0Max: 300,
  qMin: 0.3,
  qMax: 3,
  /** Új szakasz semleges alapértéke (a motor alapértéke); soha nem a völgyből vett érték. */
  f0Default: 80,
  qDefault: 0.7,
} as const;

/** A javítás sávja (6.1/4: 30–300 Hz). */
export const PS_BAND: readonly [number, number] = [30, 300];

/**
 * A figyelmeztetések küszöbei (6.1/1e: szigorúbb, mint a terv 0,2 ms-os zajküszöbe).
 * - `sigMs`: ennél nagyobb hozzáadott késés már „jelentős” (a 0,2 ms-os zajküszöb fele);
 * - `overMs`: a segédvonal fölé ennyivel lógó előnézet már túllógás;
 * - `spreadMs`: a sávon belüli szórás ennyinél nagyobb növekedése már „nő”;
 * - `outRel`: a sáv fölötti hozzáadott késés akkor jelentős, ha nagyobb a `sigMs`-nél ÉS a sávon belüli legnagyobb
 *   hozzáadott késés ennyiszeresénél. Abszolút küszöb önmagában nem elég: egy 80 Hz-es all-pass 400 Hz-en is
 *   ~0,2 ms-ot késleltet, így a terv eredeti 0,2 ms-os küszöbe szinte minden beállításra szólna.
 */
export const PS_WARN = {
  sigMs: 0.1,
  overMs: 0.1,
  spreadMs: 0.005,
  outRel: 0.1,
} as const;

export interface PhaseSmoothSection {
  f0: number;
  q: number;
}

/** Amit a `set_phase_smooth` és a profil `phase_smooth` mezője hordoz. */
export interface PhaseSmoothConfig {
  enabled: boolean;
  sections: PhaseSmoothSection[];
}

/** A motor `state.phase_smooth` mezője. `blocked: "zones"`: zónás módban a blokk nem hat. */
export interface PhaseSmoothState extends PhaseSmoothConfig {
  blocked: "zones" | null;
}

/** Fut-e a közös fázissimítás (a motor állapota szerint; zónás módban nem hat). */
export function isPhaseSmoothOn(s: { phaseSmooth: PhaseSmoothState }): boolean {
  return s.phaseSmooth.enabled && s.phaseSmooth.sections.length > 0 && s.phaseSmooth.blocked === null;
}

export const PHASE_SMOOTH_OFF: PhaseSmoothState = { enabled: false, sections: [], blocked: null };

const finite = (v: unknown): v is number => typeof v === "number" && Number.isFinite(v);

export function clampSection(s: PhaseSmoothSection): PhaseSmoothSection {
  return {
    f0: Math.min(PS_LIMITS.f0Max, Math.max(PS_LIMITS.f0Min, s.f0)),
    q: Math.min(PS_LIMITS.qMax, Math.max(PS_LIMITS.qMin, s.q)),
  };
}

/** Egy beérkező szakaszlista szűrése a motor szabálya szerint: az első 4 érvényes, az érvénytelen kimarad. */
function validSections(v: unknown): PhaseSmoothSection[] {
  if (!Array.isArray(v)) return [];
  const out: PhaseSmoothSection[] = [];
  for (const s of v) {
    if (out.length >= PS_LIMITS.maxSections) break;
    if (!s || typeof s !== "object") continue;
    const { f0, q } = s as { f0?: unknown; q?: unknown };
    if (!finite(f0) || !finite(q)) continue;
    if (f0 < PS_LIMITS.f0Min || f0 > PS_LIMITS.f0Max || q < PS_LIMITS.qMin || q > PS_LIMITS.qMax) continue;
    out.push({ f0, q });
  }
  return out;
}

/** A `state.phase_smooth` értelmezése; hiányzó vagy hibás mezőnél `null` (a hívó megtartja az előzőt). */
export function parsePhaseSmoothState(v: unknown): PhaseSmoothState | null {
  if (!v || typeof v !== "object") return null;
  const o = v as { enabled?: unknown; sections?: unknown; blocked?: unknown };
  return { enabled: Boolean(o.enabled), sections: validSections(o.sections), blocked: o.blocked === "zones" ? "zones" : null };
}

/**
 * A profil `phase_smooth` mezője, a motor `autoprofile::applyPhaseSmooth` szabályával: hiányzó vagy nem objektum
 * mező → ki, 0 szakasz; az `enabled` igazságértékként; az első 4 érvényes szakasz.
 */
export function profilePhaseSmooth(v: unknown): PhaseSmoothConfig {
  if (!v || typeof v !== "object" || Array.isArray(v)) return { enabled: false, sections: [] };
  const o = v as { enabled?: unknown; sections?: unknown };
  return { enabled: Boolean(o.enabled), sections: validSections(o.sections) };
}

/** A profilba írt alak (a `blocked` nélkül, kerekítve, mint a motor `state`-je). */
export function phaseSmoothForProfile(c: PhaseSmoothConfig): PhaseSmoothConfig {
  return {
    enabled: c.enabled,
    sections: c.sections.map((s) => ({ f0: +s.f0.toFixed(2), q: +s.q.toFixed(3) })),
  };
}

export function phaseSmoothSignature(c: PhaseSmoothConfig): string {
  const p = phaseSmoothForProfile(c);
  return `${p.enabled ? 1 : 0}|${p.sections.map((s) => `${s.f0}/${s.q}`).join(",")}`;
}

/**
 * RBJ all-pass biquad csoportkésése (ms) az `f` frekvencián – ugyanazok az együtthatók, mint a motor
 * `phase::allpassCoefficients`-ében: b0 = a2, b1 = a1, b2 = 1; a1 = −2·cos(w0)/(1+α), a2 = (1−α)/(1+α), α = sin(w0)/(2Q).
 * τ = τ(számláló) − τ(nevező), ahol egy Σ c_k·z^−k polinomé Re(Σ k·c_k·e^−jkw / Σ c_k·e^−jkw).
 */
export function allpassGdMs(f: number, f0: number, q: number, sr: number): number {
  const w0 = (2 * Math.PI * f0) / sr;
  const alpha = Math.sin(w0) / (2 * q);
  const a1 = (-2 * Math.cos(w0)) / (1 + alpha);
  const a2 = (1 - alpha) / (1 + alpha);
  const w = (2 * Math.PI * f) / sr;
  const polyGd = (c0: number, c1: number, c2: number): number => {
    // P = Σ c_k e^{-jkw}; N = Σ k c_k e^{-jkw}; τ = Re(N / P)
    const pr = c0 + c1 * Math.cos(w) + c2 * Math.cos(2 * w);
    const pi = -c1 * Math.sin(w) - c2 * Math.sin(2 * w);
    const nr = c1 * Math.cos(w) + 2 * c2 * Math.cos(2 * w);
    const ni = -c1 * Math.sin(w) - 2 * c2 * Math.sin(2 * w);
    const den = pr * pr + pi * pi;
    return den > 0 ? (nr * pr + ni * pi) / den : 0;
  };
  const samples = polyGd(a2, a1, 1) - polyGd(1, a1, a2);
  return (samples / sr) * 1000;
}

/** A szakaszok együttes hozzáadott csoportkésése (ms) a rácson. */
export function addedGdMs(freq: readonly number[], sections: readonly PhaseSmoothSection[], sr: number): number[] {
  return freq.map((f) => sections.reduce((acc, s) => acc + allpassGdMs(f, s.f0, s.q, sr), 0));
}

/** Az előnézet: a mért közös csoportkésés + a beírt szakaszoké; ahol a mérés érvénytelen, ott `null`. */
export function previewGdMs(
  res: Pick<AnalysisExcessCommonResult, "freq" | "excess_gd_ms" | "sr">,
  sections: readonly PhaseSmoothSection[]
): Array<number | null> {
  const add = addedGdMs(res.freq, sections, res.sr);
  return res.excess_gd_ms.map((v, i) => (finite(v) ? v + add[i]! : null));
}

/** A javítás sávja a vizsgált sávra vágva. */
export function psBand(bandLoHz: number, bandHiHz: number): [number, number] | null {
  const lo = Math.max(PS_BAND[0], bandLoHz);
  const hi = Math.min(PS_BAND[1], bandHiHz);
  return hi > lo ? [lo, hi] : null;
}

/**
 * S10-M4 javítás (a tulajdonos döntése: „Vissza a 30–300 Hz-hez (Javasolt)”): a felület (nézet és panel) a
 * fázissimítás sávját ebből az EGY függvényből veszi. Az alsó határ mindig 30 Hz (terv 4. döntés), az elemzés
 * kérésének 50 Hz-es alsó határától (B2c) függetlenül; a felső határ a kérés felső határára vágott 300 Hz. A 30–50 Hz
 * közti mért adat így a segédvonalba és a csúcsba is beleszámít.
 */
export function psViewBand(requestBandHiHz: number): [number, number] | null {
  return psBand(PS_BAND[0], requestBandHiHz);
}

/**
 * A segédvonal: a mért közös csoportkésés legnagyobb értéke a javítás sávjában. Csak a mérésből jön (a beírt
 * értékektől független), és a program eltérést nem számol hozzá (terv 4.2).
 */
export function helperLineMs(
  res: Pick<AnalysisExcessCommonResult, "freq" | "excess_gd_ms">,
  band: readonly [number, number] | null
): number | null {
  if (!band) return null;
  let best: number | null = null;
  res.freq.forEach((f, i) => {
    const v = res.excess_gd_ms[i];
    if (f >= band[0] && f <= band[1] && finite(v) && (best === null || v > best)) best = v;
  });
  return best;
}

export interface PhaseValley {
  /** A völgy legmélyebb pontjának frekvenciája (Hz) */
  centerHz: number;
  /** A segédvonal (a sáv mért csúcsa) alatti mélység (ms) */
  depthMs: number;
  /** A javítható sáv szélessége a javítás sávjára vágva (oktáv) */
  widthOct: number;
  loHz: number;
  hiHz: number;
}

/** A völgyadatok a motor `correctable` sávjaiból, a javítás sávjára vágva (mérési adat, nem szűrőérték). */
export function phaseValleys(
  res: Pick<AnalysisExcessCommonResult, "freq" | "excess_gd_ms" | "correctable">,
  band: readonly [number, number] | null,
  helper: number | null
): PhaseValley[] {
  if (!band || helper === null) return [];
  const out: PhaseValley[] = [];
  for (const [lo0, hi0] of res.correctable) {
    const lo = Math.max(lo0, band[0]);
    const hi = Math.min(hi0, band[1]);
    if (!(hi > lo)) continue;
    let minI = -1;
    res.freq.forEach((f, i) => {
      const v = res.excess_gd_ms[i];
      if (f >= lo && f <= hi && finite(v) && (minI < 0 || v < (res.excess_gd_ms[minI] as number))) minI = i;
    });
    if (minI < 0) continue;
    out.push({
      centerHz: res.freq[minI]!,
      depthMs: Math.max(0, helper - (res.excess_gd_ms[minI] as number)),
      widthOct: Math.log2(hi / lo),
      loHz: lo,
      hiHz: hi,
    });
  }
  return out;
}

const inBands = (f: number, bands: ReadonlyArray<readonly [number, number]> | undefined) =>
  !!bands && bands.some(([lo, hi]) => f >= lo && f <= hi);

/** Pontonkénti maszkok a rácson: a javítás sávja, völgy, bizonytalan rész. */
export function psMasks(
  res: Pick<AnalysisExcessCommonResult, "freq" | "correctable" | "dip_bands" | "raw_correctable">,
  band: readonly [number, number] | null
): { inBand: boolean[]; valley: boolean[]; uncertain: boolean[] } {
  const inBand = res.freq.map((f) => !!band && f >= band[0] && f <= band[1]);
  const valley = res.freq.map((f) => inBands(f, res.correctable));
  // Bizonytalan: völgymaszkban (vagy a kihagyásos próba előtti javítható sávban) van, de a motor nem tartotta meg
  const uncertain = res.freq.map(
    (f, i) => !valley[i] && (inBands(f, res.dip_bands) || inBands(f, res.raw_correctable))
  );
  return { inBand, valley, uncertain };
}

/**
 * S10-M3c – „völgyből púp” (a tulajdonos döntései: „Túlnyomás csak a völgyeknél (Javasolt)”, majd „Völgyből púp
 * legyen a jel (Javasolt)”). Egy mért völgy (a motor `correctable` sávja a javítás sávján belül) akkor túltöltött, ha
 * a beállítás utáni görbe ott magasabb, mint a beállítás utáni görbe a mért csúcs frekvenciáján (`PS_WARN.overMs`
 * tűréssel). A mindentáteresztő szűrő a frekvenciája alatt is késleltet, ezért a csúcs maga is megemelkedik: a
 * segédvonalhoz (a MÉRT csúcshoz) mérve a sáv alja és a csúcs melletti völgyszél szinte mindig „túllógna” (a valódi
 * B1-mérésen az első völgy 50 Hz-en csak 0,5 ms-mal van a csúcs alatt). A segédvonal helye nem változik.
 * `level`: a megemelt csúcsszint (csak a sávozás alja; nem rajzolódik ki, és szám sem jelenik meg).
 * A figyelmeztetés és az M3b sávozása is ezt használja.
 */
export function overfillMask(
  res: Pick<AnalysisExcessCommonResult, "freq" | "excess_gd_ms" | "correctable">,
  band: readonly [number, number] | null,
  add: readonly number[]
): { mask: boolean[]; level: number | null } {
  // A mért csúcs helye a javítás sávjában (ugyanaz, mint a segédvonalé)
  let peak = -1;
  if (band)
    res.freq.forEach((f, i) => {
      const v = res.excess_gd_ms[i];
      if (f >= band[0] && f <= band[1] && finite(v) && (peak < 0 || v > (res.excess_gd_ms[peak] as number))) peak = i;
    });
  if (!band || peak < 0) return { mask: res.freq.map(() => false), level: null };
  const level = (res.excess_gd_ms[peak] as number) + add[peak]!;
  const mask = res.freq.map((f, i) => {
    const v = res.excess_gd_ms[i];
    return (
      f >= band[0] &&
      f <= band[1] &&
      inBands(f, res.correctable) &&
      finite(v) &&
      v + add[i]! > level + PS_WARN.overMs
    );
  });
  return { mask, level };
}

/**
 * A figyelmeztetések fajtái (6.1/1c, 1e). A szöveg a kódból jön, szám, irány és lépés nélkül.
 * - `center_no_valley` (szakaszonként): a szakasz közepén nincs mért völgy;
 * - `over_helper`: a beállítás egy mért völgyet a megemelt csúcs fölé tölt, a völgyből púp lesz (M3c);
 * - `spread_up`: a sávon belüli szórás a beállítással nő;
 * - `out_high`: jelentős hozzáadott késés a javítás sávja fölött;
 * - `out_low`: a hozzáadott késés főként a javítás sávja alatti, nem vizsgált részre esik;
 * - `uncertain`: jelentős hatás a bizonytalan (a kihagyásos próbán nem megálló vagy nem javítható) völgyrész fölött;
 * - `no_valleys`: van szakasz, de a mérésben nincs javítható völgy.
 */
export type PhaseWarnCode = "over_helper" | "spread_up" | "out_high" | "out_low" | "uncertain" | "no_valleys";

export interface PhaseEvaluation {
  /** Globális figyelmeztetések, rögzített sorrendben */
  warnings: PhaseWarnCode[];
  /** Szakaszonként: a közepén nincs mért völgy */
  sectionNoValley: boolean[];
}

function std(xs: number[]): number {
  if (xs.length === 0) return 0;
  const m = xs.reduce((a, b) => a + b, 0) / xs.length;
  return Math.sqrt(xs.reduce((a, b) => a + (b - m) * (b - m), 0) / xs.length);
}

/** A beírt beállítás egyszeri kiértékelése (nem keres, nem illeszt, semmit nem változtat). */
export function evaluatePhaseSmooth(
  res: AnalysisExcessCommonResult,
  sections: readonly PhaseSmoothSection[],
  band: readonly [number, number] | null
): PhaseEvaluation {
  const sectionNoValley = sections.map((s) => !inBands(s.f0, res.correctable));
  const warnings: PhaseWarnCode[] = [];
  if (sections.length === 0 || !band) return { warnings, sectionNoValley };

  const add = addedGdMs(res.freq, sections, res.sr);
  const { inBand, uncertain } = psMasks(res, band);
  const over = overfillMask(res, band, add).mask.some(Boolean);
  const meas: number[] = [];
  const prev: number[] = [];
  let unc = false;
  let maxHigh = 0;
  let maxIn = 0;
  let maxLow = 0;
  res.freq.forEach((f, i) => {
    const a = add[i]!;
    if (f > PS_BAND[1]) maxHigh = Math.max(maxHigh, a);
    if (f < PS_BAND[0]) maxLow = Math.max(maxLow, a);
    if (!inBand[i]) return;
    maxIn = Math.max(maxIn, a);
    const v = res.excess_gd_ms[i];
    if (!finite(v)) return;
    meas.push(v);
    prev.push(v + a);
    if (uncertain[i] && a > PS_WARN.sigMs) unc = true;
  });
  if (res.correctable.every(([lo, hi]) => hi < band[0] || lo > band[1])) warnings.push("no_valleys");
  if (over) warnings.push("over_helper");
  if (std(prev) > std(meas) + PS_WARN.spreadMs) warnings.push("spread_up");
  if (maxHigh > Math.max(PS_WARN.sigMs, PS_WARN.outRel * maxIn)) warnings.push("out_high");
  if (maxLow > maxIn + PS_WARN.sigMs) warnings.push("out_low");
  if (unc) warnings.push("uncertain");
  return { warnings, sectionNoValley };
}
