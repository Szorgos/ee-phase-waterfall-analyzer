/**
 * Parametrikus EQ-illesztő fejhallgató / IEM-korrekcióhoz (felület nélkül).
 *
 * A szűrők válasza PONTOSAN az `eqMath.ts` digitális válasza (`compileBands` + `evalCompiledAt`) a megadott
 * mintavételi frekvencián, APO (DR) módban (mode = 6), ahogy az AutoEq-import is küldi. A motor (`ee_dsp_lsp.cpp`,
 * `FLT_DR_APO_*`, `Filter::calc_apo_filter`) ebben a módban ugyanazokat az RBJ-képleteket futtatja; nincs második
 * biquad-megvalósítás.
 *
 * Szűrők: 1 mélypolc + opcionálisan 1 magaspolc + legfeljebb N csúcsszűrő. Mohó elhelyezés (a legnagyobb maradék
 * hibánál), minden lépés után közös Levenberg–Marquardt-optimalizálás vetített (dobozos) korlátokkal és a teljes
 * válaszra vonatkozó büntetőtaggal (emelési korlátok).
 */
import { compileBands, computeAutoPreamp, evalCompiledAt } from "@/dsp/eqMath";
import {
  buildCompositeTarget,
  DEFAULT_SMOOTHING,
  HP_EQ_FILTER_MODE,
  interpolateLogF,
  levelAlignOffset,
  makeLogGrid,
  smoothVariableOctave,
  type CompositeTargetOptions,
  type FrCurve,
  type SmoothingOptions,
} from "@/dsp/headphoneTarget";
import type { FormFactor } from "@/dsp/rigMap";
import type { EqBandPayload } from "@/ws/protocol";

const TYPE_BELL = 1;
const TYPE_HI_SHELF = 3;
const TYPE_LO_SHELF = 5;

/** A motor legfeljebb ennyi sávot fogad (`include/param_block.hpp`, kMaxEqBands). */
export const ENGINE_MAX_EQ_BANDS = 32;

export interface PeqFitConstraints {
  /** Csúcsszűrők legnagyobb száma (a polcokon felül). */
  maxPeaks: number;
  useHighShelf: boolean;
  peakQMin: number;
  peakQMax: number;
  shelfQMin: number;
  shelfQMax: number;
  lowShelfMinHz: number;
  lowShelfMaxHz: number;
  highShelfMinHz: number;
  highShelfMaxHz: number;
  /** Egy szűrő és a teljes EQ legnagyobb emelése (dB). */
  maxBoostDb: number;
  /** Legnagyobb vágás (dB, pozitív szám). */
  maxCutDb: number;
  /** E fölött csak vágás, vagy legfeljebb `trebleMaxBoostDb` emelés legfeljebb `trebleBoostMaxQ` Q-val. */
  trebleLimitHz: number;
  trebleMaxBoostDb: number;
  trebleBoostMaxQ: number;
  /** E alatt a mélyemelés legfeljebb `subBassMaxBoostDb`. */
  subBassHz: number;
  subBassMaxBoostDb: number;
  /** E fölötti mélyemelésnél (40 Hz alatt) figyelmeztetés. */
  subBassWarnDb: number;
  fitMinHz: number;
  fitMaxHz: number;
  /** A legmagasabb használt frekvencia = nyquistFactor · fs. */
  nyquistFactor: number;
  /** A `trebleLimitHz` fölötti pontok súlya az illesztésben. */
  trebleWeight: number;
  /** Ha a súlyozott maradék hiba mindenhol ez alatt van, nem kerül be újabb csúcsszűrő. */
  stopDb: number;
  /** Ennél kisebb erősítésű csúcsszűrő kimarad. */
  minBandGainDb: number;
}

const BASE_CONSTRAINTS: PeqFitConstraints = {
  maxPeaks: 10,
  useHighShelf: true,
  peakQMin: 0.5,
  peakQMax: 6,
  shelfQMin: 0.4,
  shelfQMax: 1.0,
  lowShelfMinHz: 30,
  lowShelfMaxHz: 250,
  highShelfMinHz: 5000,
  highShelfMaxHz: 12000,
  maxBoostDb: 6,
  maxCutDb: 12,
  trebleLimitHz: 9000,
  trebleMaxBoostDb: 2.5,
  trebleBoostMaxQ: 1.0,
  subBassHz: 40,
  subBassMaxBoostDb: 4,
  subBassWarnDb: 2,
  fitMinHz: 20,
  fitMaxHz: 16000,
  nyquistFactor: 0.45,
  trebleWeight: 0.5,
  stopDb: 0.5,
  minBandGainDb: 0.3,
};

/** Alapértelmezett korlátok a formához: fejhallgatónál 9 kHz, IEM-nél és fülhallgatónál 11 kHz a magas határ. */
export function defaultFitConstraints(form: FormFactor = "over-ear"): PeqFitConstraints {
  const inEar = form === "in-ear" || form === "earbud";
  return { ...BASE_CONSTRAINTS, trebleLimitHz: inEar ? 11000 : 9000 };
}

export type HpFitWarningCode =
  | "fit_range_limited_by_fs" // a mintavételi frekvencia miatt az illesztés felső határa kisebb (hz)
  | "measurement_range_extrapolated" // a mérés nem fedi le az illesztési tartományt (hz: a lefedett határ)
  | "boost_limited" // a cél több emelést kért, mint a megengedett (hz, db: a levágott többlet)
  | "treble_boost_limited" // magas tartományban levágott emelés (hz, db)
  | "sub_bass_boost_limited" // 40 Hz alatt levágott emelés (hz, db)
  | "sub_bass_boost" // a kész EQ 40 Hz alatt érdemben emel (hz, db: az emelés)
  | "residual_high" // a maradék hiba (RMS) nagy (db)
  | "lr_mismatch"; // átlagolt módban a bal és jobb csatorna mérése erősen eltér (db: átlagos eltérés)

export interface HpFitWarning {
  code: HpFitWarningCode;
  channel?: "L" | "R";
  hz?: number;
  db?: number;
}

export interface PeqFitResult {
  bands: EqBandPayload[];
  /** Az EQ válasza (dB) a rács pontjain, a kerekített sávokkal. */
  responseDb: number[];
  /** A korlátokra levágott kívánt korrekció (dB) a rács pontjain. */
  desiredDb: number[];
  residualPeakDb: number;
  residualRmsDb: number;
  warnings: HpFitWarning[];
}

// ---------------------------------------------------------------- belső paraméterezés

type BandKind = "ls" | "pk" | "hs";

interface FitBand {
  kind: BandKind;
  lf: number; // log2(freq)
  gain: number;
  lq: number; // ln(q)
}

function bandType(kind: BandKind): number {
  return kind === "ls" ? TYPE_LO_SHELF : kind === "hs" ? TYPE_HI_SHELF : TYPE_BELL;
}

function toPayload(b: FitBand): EqBandPayload {
  return {
    type: bandType(b.kind),
    mode: HP_EQ_FILTER_MODE,
    slope: 0,
    freq: Math.pow(2, b.lf),
    gain: b.gain,
    q: Math.exp(b.lq),
    width: 4,
  };
}

function clamp(x: number, lo: number, hi: number): number {
  return x < lo ? lo : x > hi ? hi : x;
}

/** A korlátok közti átmenet szélessége (oktáv): a lépcsős korlát egymás melletti, nagy Q-jú szűrőket szülne. */
const LIMIT_RAMP_OCT = 1;

/**
 * Az emelés felső határa egy frekvencián (a teljes EQ-ra és a kívánt görbére). `subBassHz` alatt és `trebleLimitHz`
 * fölött a szigorúbb határ érvényes; a határ előtt (illetve után) egy oktávon log-f szerint lineárisan áll át.
 */
function boostLimitAt(f: number, c: PeqFitConstraints): number {
  let lim = c.maxBoostDb;
  const lt = Math.log2(f / c.trebleLimitHz);
  if (lt >= 0) lim = Math.min(lim, c.trebleMaxBoostDb);
  else if (lt > -LIMIT_RAMP_OCT && c.trebleMaxBoostDb < lim) {
    lim = Math.min(lim, c.trebleMaxBoostDb + (c.maxBoostDb - c.trebleMaxBoostDb) * (-lt / LIMIT_RAMP_OCT));
  }
  const ls = Math.log2(f / c.subBassHz);
  if (ls <= 0) lim = Math.min(lim, c.subBassMaxBoostDb);
  else if (ls < LIMIT_RAMP_OCT && c.subBassMaxBoostDb < c.maxBoostDb) {
    lim = Math.min(lim, c.subBassMaxBoostDb + (c.maxBoostDb - c.subBassMaxBoostDb) * (ls / LIMIT_RAMP_OCT));
  }
  return lim;
}

/** Egy sáv paramétereinek vetítése a megengedett tartományba. */
function project(b: FitBand, c: PeqFitConstraints, fMaxEff: number): FitBand {
  let fLo: number;
  let fHi: number;
  let qLo: number;
  let qHi: number;
  if (b.kind === "ls") {
    [fLo, fHi, qLo, qHi] = [c.lowShelfMinHz, c.lowShelfMaxHz, c.shelfQMin, c.shelfQMax];
  } else if (b.kind === "hs") {
    [fLo, fHi, qLo, qHi] = [c.highShelfMinHz, Math.min(c.highShelfMaxHz, fMaxEff), c.shelfQMin, c.shelfQMax];
  } else {
    [fLo, fHi, qLo, qHi] = [c.fitMinHz, fMaxEff, c.peakQMin, c.peakQMax];
  }
  const lf = clamp(b.lf, Math.log2(fLo), Math.log2(Math.max(fLo, fHi)));
  const f = Math.pow(2, lf);
  let gHi = c.maxBoostDb;
  let qMax = qHi;
  if (b.kind === "hs" || (b.kind === "pk" && f > c.trebleLimitHz)) {
    gHi = Math.min(gHi, c.trebleMaxBoostDb);
    if (b.kind === "pk" && b.gain > 0) qMax = Math.min(qMax, c.trebleBoostMaxQ);
  }
  if (b.kind === "pk" && f < c.subBassHz) gHi = Math.min(gHi, c.subBassMaxBoostDb);
  const gain = clamp(b.gain, -c.maxCutDb, gHi);
  const lq = clamp(b.lq, Math.log(qLo), Math.log(Math.max(qLo, qMax)));
  return { kind: b.kind, lf, gain, lq };
}

/** Egy sáv `eqMath`-válasza (dB) a megadott frekvenciákon. */
function bandResponse(b: FitBand, freqs: readonly number[], sr: number): Float64Array {
  const compiled = compileBands([toPayload(b)], sr);
  const out = new Float64Array(freqs.length);
  for (let i = 0; i < freqs.length; i++) out[i] = evalCompiledAt(compiled, freqs[i]!, sr).magDb;
  return out;
}

/** Sávlista `eqMath`-válasza (dB) a megadott frekvenciákon. */
export function evalBandsDb(bands: readonly EqBandPayload[], freqs: readonly number[], sr: number): number[] {
  const compiled = compileBands(bands, sr);
  return freqs.map((f) => (compiled.length > 0 ? evalCompiledAt(compiled, f, sr).magDb : 0));
}

/** Lineáris egyenletrendszer (n×n) megoldása részleges főelemkiválasztással; szinguláris esetben null. */
function solveLinear(a: Float64Array[], rhs: Float64Array): Float64Array | null {
  const n = rhs.length;
  const m = a.map((row) => Float64Array.from(row));
  const x = Float64Array.from(rhs);
  for (let col = 0; col < n; col++) {
    let piv = col;
    for (let r = col + 1; r < n; r++) if (Math.abs(m[r]![col]!) > Math.abs(m[piv]![col]!)) piv = r;
    if (Math.abs(m[piv]![col]!) < 1e-14) return null;
    if (piv !== col) {
      [m[piv], m[col]] = [m[col]!, m[piv]!];
      [x[piv], x[col]] = [x[col]!, x[piv]!];
    }
    const rowC = m[col]!;
    for (let r = col + 1; r < n; r++) {
      const rowR = m[r]!;
      const fct = rowR[col]! / rowC[col]!;
      if (fct === 0) continue;
      for (let k = col; k < n; k++) rowR[k] = rowR[k]! - fct * rowC[k]!;
      x[r] = x[r]! - fct * x[col]!;
    }
  }
  for (let r = n - 1; r >= 0; r--) {
    let s = x[r]!;
    const row = m[r]!;
    for (let k = r + 1; k < n; k++) s -= row[k]! * x[k]!;
    x[r] = s / row[r]!;
  }
  return x;
}

interface FitProblem {
  freqs: number[]; // a használt rácspontok (≤ nyquistFactor·fs)
  desired: Float64Array; // levágott kívánt korrekció
  weight: Float64Array; // illesztési súly (0 az illesztési tartományon kívül)
  limit: Float64Array; // emelési korlát a teljes EQ-ra
  sr: number;
  c: PeqFitConstraints;
  fMaxEff: number;
}

const PENALTY_WEIGHT = 3;
const GAIN_RIDGE = 0.03;
const STEP = [0.002, 0.01, 0.002] as const; // véges differencia: log2 f, dB, ln q
const CONVERGE_REL = 1e-4;
/** Új csúcsszűrő nem kerülhet egy meglévőhöz ennél közelebb (oktáv); ennél közelebbieket összevonunk. */
const MIN_PEAK_SPACING_OCT = 1 / 12;
const MERGE_SPACING_OCT = 1 / 24;

function residuals(p: FitProblem, total: Float64Array, bands: readonly FitBand[]): Float64Array {
  const n = p.freqs.length;
  const r = new Float64Array(2 * n + bands.length);
  for (let i = 0; i < n; i++) {
    r[i] = p.weight[i]! * (total[i]! - p.desired[i]!);
    const over = total[i]! - p.limit[i]!;
    r[n + i] = over > 0 ? PENALTY_WEIGHT * over : 0;
  }
  for (let b = 0; b < bands.length; b++) r[2 * n + b] = GAIN_RIDGE * bands[b]!.gain;
  return r;
}

function sumSq(r: Float64Array): number {
  let s = 0;
  for (let i = 0; i < r.length; i++) s += r[i]! * r[i]!;
  return s;
}

/** Közös Levenberg–Marquardt-optimalizálás vetítéssel. */
function optimize(p: FitProblem, start: FitBand[], maxIter: number): FitBand[] {
  const n = p.freqs.length;
  let bands = start.map((b) => project(b, p.c, p.fMaxEff));
  let resp = bands.map((b) => bandResponse(b, p.freqs, p.sr));
  const totalOf = (rs: Float64Array[]): Float64Array => {
    const t = new Float64Array(n);
    for (const r of rs) for (let i = 0; i < n; i++) t[i] = t[i]! + r[i]!;
    return t;
  };
  let total = totalOf(resp);
  let r = residuals(p, total, bands);
  let cost = sumSq(r);
  let lambda = 1e-2;
  let slow = 0;
  const M = bands.length * 3;

  for (let iter = 0; iter < maxIter; iter++) {
    // Jacobi-mátrix oszlopai (csak az adott sáv válasza változik)
    const cols: Float64Array[] = [];
    for (let b = 0; b < bands.length; b++) {
      const base = bands[b]!;
      for (let k = 0; k < 3; k++) {
        const pert: FitBand = { ...base };
        if (k === 0) pert.lf += STEP[0];
        else if (k === 1) pert.gain += STEP[1];
        else pert.lq += STEP[2];
        const rb = bandResponse(pert, p.freqs, p.sr);
        const col = new Float64Array(r.length);
        const step = STEP[k as 0 | 1 | 2];
        for (let i = 0; i < n; i++) {
          const dH = (rb[i]! - resp[b]![i]!) / step;
          col[i] = p.weight[i]! * dH;
          col[n + i] = total[i]! - p.limit[i]! > 0 ? PENALTY_WEIGHT * dH : 0;
        }
        if (k === 1) col[2 * n + b] = GAIN_RIDGE;
        cols.push(col);
      }
    }
    const jtj: Float64Array[] = [];
    const jtr = new Float64Array(M);
    for (let a = 0; a < M; a++) {
      jtj.push(new Float64Array(M));
      let s = 0;
      for (let i = 0; i < r.length; i++) s += cols[a]![i]! * r[i]!;
      jtr[a] = -s;
    }
    for (let a = 0; a < M; a++) {
      for (let bIdx = a; bIdx < M; bIdx++) {
        let s = 0;
        const ca = cols[a]!;
        const cb = cols[bIdx]!;
        for (let i = 0; i < r.length; i++) s += ca[i]! * cb[i]!;
        jtj[a]![bIdx] = s;
        jtj[bIdx]![a] = s;
      }
    }

    let improved = false;
    for (let attempt = 0; attempt < 8; attempt++) {
      const aMat = jtj.map((row, i) => {
        const c2 = Float64Array.from(row);
        c2[i] = c2[i]! + lambda * (row[i]! + 1e-9);
        return c2;
      });
      const delta = solveLinear(aMat, jtr);
      if (!delta) {
        lambda *= 10;
        continue;
      }
      const trial = bands.map((b, i) =>
        project(
          { kind: b.kind, lf: b.lf + delta[3 * i]!, gain: b.gain + delta[3 * i + 1]!, lq: b.lq + delta[3 * i + 2]! },
          p.c,
          p.fMaxEff
        )
      );
      const tResp = trial.map((b) => bandResponse(b, p.freqs, p.sr));
      const tTotal = totalOf(tResp);
      const tr = residuals(p, tTotal, trial);
      const tCost = sumSq(tr);
      if (tCost < cost) {
        const rel = (cost - tCost) / Math.max(cost, 1e-12);
        bands = trial;
        resp = tResp;
        total = tTotal;
        r = tr;
        cost = tCost;
        lambda = Math.max(1e-7, lambda / 3);
        improved = true;
        // Leállás, ha egymás után többször alig javul a hiba
        slow = rel < CONVERGE_REL ? slow + 1 : 0;
        if (slow >= 3) return bands;
        break;
      }
      lambda *= 4;
    }
    if (!improved) break;
  }
  return bands;
}

/** Sávszélesség (oktáv) a maradék csúcsának félmagasságánál → kezdő Q. */
function estimateQ(freqs: readonly number[], e: Float64Array, k: number, c: PeqFitConstraints): number {
  const v = e[k]!;
  const half = Math.abs(v) / 2;
  const sign = Math.sign(v);
  let lo = k;
  let hi = k;
  while (lo > 0 && sign * e[lo - 1]! > half) lo--;
  while (hi < freqs.length - 1 && sign * e[hi + 1]! > half) hi++;
  const bw = Math.max(1 / 12, Math.log2(freqs[hi]! / freqs[lo]!));
  const q = Math.sqrt(Math.pow(2, bw)) / (Math.pow(2, bw) - 1);
  return clamp(q, c.peakQMin, c.peakQMax);
}

function meanInRange(freqs: readonly number[], v: Float64Array, lo: number, hi: number): number {
  let s = 0;
  let n = 0;
  for (let i = 0; i < freqs.length; i++) {
    if (freqs[i]! >= lo && freqs[i]! <= hi) {
      s += v[i]!;
      n++;
    }
  }
  return n > 0 ? s / n : 0;
}

/**
 * A `MERGE_SPACING_OCT`-nál közelebbi csúcsszűrőket egy szűrővé vonja össze: az erősítések összeadódnak, a frekvencia
 * az erősítéssel súlyozott (log) átlag, a Q a nagyobb erősítésűé. A végső optimalizálás ezután finomít.
 */
function mergeClosePeaks(bands: readonly FitBand[]): FitBand[] {
  const others = bands.filter((b) => b.kind !== "pk");
  const peaks = bands.filter((b) => b.kind === "pk").sort((a, b) => a.lf - b.lf);
  const out: FitBand[] = [];
  for (const p of peaks) {
    const last = out[out.length - 1];
    if (last && p.lf - last.lf < MERGE_SPACING_OCT) {
      const wa = Math.abs(last.gain);
      const wb = Math.abs(p.gain);
      const lf = wa + wb > 0 ? (last.lf * wa + p.lf * wb) / (wa + wb) : (last.lf + p.lf) / 2;
      out[out.length - 1] = { kind: "pk", lf, gain: last.gain + p.gain, lq: wa >= wb ? last.lq : p.lq };
    } else {
      out.push({ ...p });
    }
  }
  return [...others, ...out];
}

function roundBand(b: FitBand, c: PeqFitConstraints, fMaxEff: number): FitBand {
  const f = Math.round(Math.pow(2, b.lf) * 10) / 10;
  const g = Math.round(b.gain * 100) / 100;
  const q = Math.round(Math.exp(b.lq) * 1000) / 1000;
  return project({ kind: b.kind, lf: Math.log2(f), gain: g, lq: Math.log(q) }, c, fMaxEff);
}

/**
 * Szűrőkészlet illesztése egy kívánt korrekciós görbéhez (`desiredDb`, a `grid` pontjain).
 * A visszaadott `responseDb` a kerekített sávok `eqMath`-válasza.
 */
export function fitPeq(
  grid: readonly number[],
  desiredDb: readonly number[],
  sampleRate: number,
  constraints: Partial<PeqFitConstraints> = {}
): PeqFitResult {
  if (grid.length !== desiredDb.length) throw new RangeError("A rács és a kívánt görbe hossza eltér");
  if (!(sampleRate >= 8000)) throw new RangeError("Hibás mintavételi frekvencia");
  const c: PeqFitConstraints = { ...BASE_CONSTRAINTS, ...constraints };
  c.maxPeaks = clamp(Math.floor(c.maxPeaks), 0, ENGINE_MAX_EQ_BANDS - 2);
  const warnings: HpFitWarning[] = [];

  const fNyq = c.nyquistFactor * sampleRate;
  const fMaxEff = Math.min(c.fitMaxHz, fNyq);
  if (fMaxEff < c.fitMaxHz) warnings.push({ code: "fit_range_limited_by_fs", hz: Math.round(fMaxEff) });

  // Csak a nyquistFactor·fs alatti rácspontok számítanak.
  const idx: number[] = [];
  for (let i = 0; i < grid.length; i++) if (grid[i]! <= fNyq) idx.push(i);
  const freqs = idx.map((i) => grid[i]!);
  const n = freqs.length;

  const desired = new Float64Array(n);
  const weight = new Float64Array(n);
  const limit = new Float64Array(n);
  const excess: Record<"boost_limited" | "treble_boost_limited" | "sub_bass_boost_limited", { hz: number; db: number }> = {
    boost_limited: { hz: 0, db: 0 },
    treble_boost_limited: { hz: 0, db: 0 },
    sub_bass_boost_limited: { hz: 0, db: 0 },
  };
  for (let j = 0; j < n; j++) {
    const f = freqs[j]!;
    const d = desiredDb[idx[j]!]!;
    const lim = boostLimitAt(f, c);
    limit[j] = lim;
    const inFit = f >= c.fitMinHz && f <= fMaxEff;
    weight[j] = inFit ? (f > c.trebleLimitHz ? c.trebleWeight : 1) : 0;
    desired[j] = clamp(d, -c.maxCutDb, lim);
    if (inFit && d - lim > 0) {
      const key =
        lim >= c.maxBoostDb
          ? "boost_limited"
          : f < Math.sqrt(c.subBassHz * c.trebleLimitHz)
            ? "sub_bass_boost_limited"
            : "treble_boost_limited";
      if (d - lim > excess[key].db) excess[key] = { hz: Math.round(f), db: d - lim };
    }
  }
  for (const key of Object.keys(excess) as Array<keyof typeof excess>) {
    if (excess[key].db > 0.5) {
      warnings.push({ code: key, hz: excess[key].hz, db: Math.round(excess[key].db * 10) / 10 });
    }
  }

  const prob: FitProblem = { freqs, desired, weight, limit, sr: sampleRate, c, fMaxEff };

  // 1. Polcok
  let bands: FitBand[] = [
    {
      kind: "ls",
      lf: Math.log2(105),
      gain: meanInRange(freqs, desired, c.fitMinHz, 60),
      lq: Math.log(0.7),
    },
  ];
  if (c.useHighShelf) {
    bands.push({
      kind: "hs",
      lf: Math.log2(Math.min(10000, c.highShelfMaxHz, fMaxEff)),
      gain: meanInRange(freqs, desired, 10000, fMaxEff),
      lq: Math.log(0.7),
    });
  }
  bands = optimize(prob, bands, 25);

  // 2. Mohó csúcsszűrő-elhelyezés
  const currentError = (bs: readonly FitBand[]): Float64Array => {
    const e = Float64Array.from(desired);
    for (const b of bs) {
      const rb = bandResponse(b, freqs, sampleRate);
      for (let i = 0; i < n; i++) e[i] = e[i]! - rb[i]!;
    }
    return e;
  };
  let peaks = 0;
  while (peaks < c.maxPeaks) {
    const e = currentError(bands);
    const centers = bands.filter((b) => b.kind === "pk").map((b) => b.lf);
    let k = -1;
    let best = 0;
    for (let i = 0; i < n; i++) {
      const v = Math.abs(e[i]!) * weight[i]!;
      if (v <= best) continue;
      const lf = Math.log2(freqs[i]!);
      if (centers.some((cl) => Math.abs(cl - lf) < MIN_PEAK_SPACING_OCT)) continue;
      best = v;
      k = i;
    }
    if (k < 0 || best < c.stopDb) break;
    bands.push({ kind: "pk", lf: Math.log2(freqs[k]!), gain: e[k]!, lq: Math.log(estimateQ(freqs, e, k, c)) });
    peaks++;
    bands = optimize(prob, bands, 15);
  }

  // 3. Végső közös optimalizálás; a (majdnem) azonos helyű csúcsszűrők összevonása, a hatástalanok elhagyása
  bands = optimize(prob, bands, 80);
  const merged = mergeClosePeaks(bands);
  const kept = merged.filter((b) => b.kind !== "pk" || Math.abs(b.gain) >= c.minBandGainDb);
  if (kept.length !== bands.length) bands = optimize(prob, kept, 60);
  bands = bands.filter((b) => b.kind === "pk" || Math.abs(b.gain) >= 0.05);

  // 4. Kerekítés, rendezés (mélypolc, csúcsok frekvencia szerint, magaspolc)
  const order: Record<BandKind, number> = { ls: 0, pk: 1, hs: 2 };
  // (A változónév szándékosan nem „rounded”: a Tailwind a .ts forrásban is osztálynevet keres, és a dist megváltozna.)
  const finalBands = bands
    .map((b) => roundBand(b, c, fMaxEff))
    .sort((a, b) => order[a.kind] - order[b.kind] || a.lf - b.lf);
  const payload = finalBands.map(toPayload).map((b) => ({
    ...b,
    freq: Math.round(b.freq * 10) / 10,
    gain: Math.round(b.gain * 100) / 100,
    q: Math.round(b.q * 1000) / 1000,
  }));

  const responseFull = evalBandsDb(payload, grid, sampleRate);
  let peak = 0;
  let ss = 0;
  let cnt = 0;
  for (let j = 0; j < n; j++) {
    const f = freqs[j]!;
    if (f < c.fitMinHz || f > fMaxEff) continue;
    const e = desired[j]! - responseFull[idx[j]!]!;
    peak = Math.max(peak, Math.abs(e));
    ss += e * e;
    cnt++;
  }
  const rms = cnt > 0 ? Math.sqrt(ss / cnt) : 0;

  // Mélyemelés-figyelmeztetés (40 Hz alatt)
  let subMax = 0;
  let subHz = 0;
  for (let i = 0; i < grid.length; i++) {
    if (grid[i]! < c.subBassHz && responseFull[i]! > subMax) {
      subMax = responseFull[i]!;
      subHz = grid[i]!;
    }
  }
  if (subMax > c.subBassWarnDb) {
    warnings.push({ code: "sub_bass_boost", hz: Math.round(subHz), db: Math.round(subMax * 10) / 10 });
  }
  if (rms > 1.5) warnings.push({ code: "residual_high", db: Math.round(rms * 100) / 100 });

  // A kívánt görbe a teljes rácsra (a nyquistFactor·fs fölötti pontokon 0)
  const desiredFull = grid.map(() => 0);
  for (let j = 0; j < n; j++) desiredFull[idx[j]!] = desired[j]!;

  return {
    bands: payload,
    responseDb: responseFull,
    desiredDb: desiredFull,
    residualPeakDb: Math.round(peak * 100) / 100,
    residualRmsDb: Math.round(rms * 100) / 100,
    warnings,
  };
}

// ---------------------------------------------------------------- teljes fejhallgató-korrekció

export type ChannelMode = "average" | "separate";

export interface HeadphoneCorrectionInput {
  /** Nyers mérés; ha csak `L` van, az mindkét csatornára érvényes. */
  measurement: { L: FrCurve; R?: FrCurve };
  /** Alapcélgörbe (letöltött AutoEq-célgörbe), vagy null a lapos célhoz. */
  baseTarget: FrCurve | null;
  /** Ízlés-csúszkák (dőlés, polcok). A `sampleRate` mezőt a `sampleRate` paraméter felülírja. */
  composite?: Partial<Omit<CompositeTargetOptions, "sampleRate">>;
  /** Az EQ (motor) mintavételi frekvenciája. */
  sampleRate: number;
  form?: FormFactor;
  /** Átlagolt (alapértelmezett) vagy csatornánként külön illesztés. */
  channelMode?: ChannelMode;
  smoothing?: Partial<SmoothingOptions>;
  constraints?: Partial<PeqFitConstraints>;
  /** Rácssűrűség (pont/oktáv), alapértelmezés 24. */
  pointsPerOctave?: number;
}

export interface ChannelCorrection {
  channel: "L" | "R" | "LR";
  /**
   * A csatorna mérésére adott szinteltolás (dB). Átlagolt módban a két csatorna átlagáé (egy közös érték), külön
   * módban csatornánként a saját simított görbéjéből számolt, így a bal–jobb szintkülönbséget az EQ nem korrigálja.
   */
  levelOffsetDb: number;
  /** A simított, szintre illesztett mérés (dB) a rácson. */
  measurementDb: number[];
  /** A kívánt (levágott) korrekció. */
  desiredDb: number[];
  /** Az EQ válasza. */
  eqDb: number[];
  /** A korrigált mérés = mérés + EQ. */
  correctedDb: number[];
  residualPeakDb: number;
  residualRmsDb: number;
}

export interface HeadphoneCorrectionResult {
  bands: EqBandPayload[];
  bandsR: EqBandPayload[];
  eqSplit: boolean;
  /** A meglévő `computeAutoPreamp` eredménye ugyanazon a mintavételi frekvencián. */
  preamp: { peakDb: number; recommendedPreamp: number };
  sampleRate: number;
  grid: number[];
  /** Az összetett cél (dB) a rácson. */
  targetDb: number[];
  /** Csatornánkénti eredmény; a szinteltolás is itt van (`levelOffsetDb`). */
  channels: ChannelCorrection[];
  warnings: HpFitWarning[];
}

/**
 * Teljes számítás: mérés (+ cél) → simítás → szintillesztés → kívánt korrekció → PEQ-illesztés → preamp.
 */
export function computeHeadphoneCorrection(input: HeadphoneCorrectionInput): HeadphoneCorrectionResult {
  const sr = input.sampleRate;
  const form = input.form ?? "over-ear";
  const constraints: PeqFitConstraints = { ...defaultFitConstraints(form), ...input.constraints };
  const grid = makeLogGrid(20, 20000, input.pointsPerOctave ?? 24);
  const targetDb = buildCompositeTarget(grid, input.baseTarget, { ...input.composite, sampleRate: sr });
  const smoothing = { ...DEFAULT_SMOOTHING, ...input.smoothing };
  const warnings: HpFitWarning[] = [];

  const fMaxEff = Math.min(constraints.fitMaxHz, constraints.nyquistFactor * sr);
  const checkCoverage = (curve: FrCurve, ch: "L" | "R"): void => {
    const lo = curve.freq[0]!;
    const hi = curve.freq[curve.freq.length - 1]!;
    if (lo > constraints.fitMinHz * 1.1) warnings.push({ code: "measurement_range_extrapolated", channel: ch, hz: Math.round(lo) });
    if (hi < fMaxEff * 0.9) warnings.push({ code: "measurement_range_extrapolated", channel: ch, hz: Math.round(hi) });
  };
  const L = input.measurement.L;
  const R = input.measurement.R;
  checkCoverage(L, "L");
  if (R) checkCoverage(R, "R");

  const rawL = interpolateLogF(L, grid);
  const rawR = R ? interpolateLogF(R, grid) : null;
  const avgRaw = rawR ? rawL.map((v, i) => (v + rawR[i]!) / 2) : rawL;
  const avgSmooth = smoothVariableOctave(grid, avgRaw, smoothing);

  const mode: ChannelMode = rawR ? (input.channelMode ?? "average") : "average";
  if (rawR && mode === "average") {
    let s = 0;
    let n = 0;
    for (let i = 0; i < grid.length; i++) {
      if (grid[i]! < 100 || grid[i]! > 10000) continue;
      s += Math.abs(rawL[i]! - rawR[i]!);
      n++;
    }
    const meanDiff = n > 0 ? s / n : 0;
    if (meanDiff > 2) warnings.push({ code: "lr_mismatch", db: Math.round(meanDiff * 10) / 10 });
  }

  const fitChannel = (
    smoothDb: number[],
    ch: ChannelCorrection["channel"]
  ): { fit: PeqFitResult; corr: ChannelCorrection } => {
    // Szintillesztés a csatorna saját simított görbéjén (átlagolt módban ez az átlag): az EQ csak az alakot javítja.
    const levelOffsetDb = levelAlignOffset(grid, smoothDb, targetDb);
    const meas = smoothDb.map((v) => v + levelOffsetDb);
    const desired = targetDb.map((t, i) => t - meas[i]!);
    const fit = fitPeq(grid, desired, sr, constraints);
    const corr: ChannelCorrection = {
      channel: ch,
      levelOffsetDb,
      measurementDb: meas,
      desiredDb: fit.desiredDb,
      eqDb: fit.responseDb,
      correctedDb: meas.map((m, i) => m + fit.responseDb[i]!),
      residualPeakDb: fit.residualPeakDb,
      residualRmsDb: fit.residualRmsDb,
    };
    for (const w of fit.warnings) warnings.push(ch === "LR" ? w : { ...w, channel: ch });
    return { fit, corr };
  };

  if (mode === "separate" && rawR) {
    const a = fitChannel(smoothVariableOctave(grid, rawL, smoothing), "L");
    const b = fitChannel(smoothVariableOctave(grid, rawR, smoothing), "R");
    const preamp = computeAutoPreamp(a.fit.bands, b.fit.bands, true, sr);
    return {
      bands: a.fit.bands,
      bandsR: b.fit.bands,
      eqSplit: true,
      preamp,
      sampleRate: sr,
      grid,
      targetDb,
      channels: [a.corr, b.corr],
      warnings: dedupeWarnings(warnings),
    };
  }

  const one = fitChannel(avgSmooth, rawR ? "LR" : "L");
  const preamp = computeAutoPreamp(one.fit.bands, [], false, sr);
  return {
    bands: one.fit.bands,
    bandsR: [],
    eqSplit: false,
    preamp,
    sampleRate: sr,
    grid,
    targetDb,
    channels: [one.corr],
    warnings: dedupeWarnings(warnings),
  };
}

function dedupeWarnings(ws: HpFitWarning[]): HpFitWarning[] {
  const seen = new Set<string>();
  return ws.filter((w) => {
    const k = `${w.code}|${w.channel ?? ""}|${w.hz ?? ""}`;
    if (seen.has(k)) return false;
    seen.add(k);
    return true;
  });
}
