/**
 * Basszus-összhang (L3): a felület tiszta segédfüggvényei.
 *
 * - A motor a `state.caps` „bass_joint” képessége mellett számolja ki a két hangfal basszusszűrőit egy hallgatóhelyre,
 *   a megtartott IR-ű „both” mérésekből (`analysis_request` `kind: "bass_joint"`). A felület csak kér, megjelenít és a
 *   felhasználó gombnyomására alkalmaz; magától semmit nem állít be.
 * - Az alkalmazás a meglévő külön bal / jobb EQ-ba ír (`set_eq` `split: 1`, `set_preamp`, szükség esetén
 *   `set_eq_mode`). A sáv (alapból 250 Hz) fölötti meglévő sávok maradnak (a szobakorrekció felső része), a sáv alatti
 *   és a sávba eső sávok helyére a javaslat kerül. A motor sávkerete csatornánként 32.
 * - Az alkalmazás előtti EQ-állapot (pillanatkép) a böngésző tárolójában is megmarad (az S2c mintája), így a „Vissza”
 *   újratöltés után is pontosan azt állítja vissza.
 */

import type { AnalysisBassJointResult, BassJointMode, BassJointModel, EqBandPayload } from "@/ws/protocol";

export const BASS_JOINT_CAP = "bass_joint";
/** A motor sávkerete csatornánként (`kMaxEqBands`). */
export const EQ_MAX_BANDS = 32;
/** Az EQ-módok (`set_eq_mode`): 0 IIR, 1 FIR, 2 FFT, 3 SPM. */
export const EQ_MODE_IIR = 0;
export const EQ_MODE_FFT = 2;
/** A választható sávhatárok és alapértékek (a motor 10–250 Hz-es rácsán belül). */
export const BASS_JOINT_F_LO = [20, 25, 30, 40] as const;
export const BASS_JOINT_F_HI = [120, 160, 200, 250] as const;
export const BASS_JOINT_DEFAULTS = { fLo: 20, fHi: 250, maxBands: 30, maxBoostDb: 6, mode: "auto" as BassJointMode };
/** A kérés legfeljebb ennyi ideig várhat (Pi-n a számítás több másodperc is lehet). */
export const BASS_JOINT_TIMEOUT_MS = 120000;

export function hasBassJointCap(caps: readonly string[]): boolean {
  return caps.includes(BASS_JOINT_CAP);
}

export interface BassJointSettings {
  fLo: number;
  fHi: number;
  maxBands: number;
  maxBoostDb: number;
  mode: BassJointMode;
}

/**
 * Felajánlható-e: „both” mérés kell, legalább 2 megtartott IR-ű ponttal, telefonos pont nélkül (K30: a telefon bemenete
 * a mélyet levághatja). Ha nem, a hiányzó feltétel kulcsa.
 */
export type BassJointGate =
  | { ok: true; points: number }
  | { ok: false; reason: "phone" | "notBoth" | "fewPoints"; points: number };

export function bassJointGate(
  resultChannel: string | null | undefined,
  pointsWithIr: number,
  phoneSeries = false
): BassJointGate {
  if (phoneSeries) return { ok: false, reason: "phone", points: pointsWithIr };
  if (resultChannel !== "both") return { ok: false, reason: "notBoth", points: pointsWithIr };
  if (pointsWithIr < 2) return { ok: false, reason: "fewPoints", points: pointsWithIr };
  return { ok: true, points: pointsWithIr };
}

/** A kérés (a motor `analysis_request` „bass_joint” alakja). */
export function bassJointRequest(req: string, s: BassJointSettings) {
  return {
    type: "analysis_request" as const,
    kind: "bass_joint" as const,
    req,
    f_lo: s.fLo,
    f_hi: s.fHi,
    max_bands: Math.round(s.maxBands),
    max_boost_db: s.maxBoostDb,
    mode: s.mode,
  };
}

/** A motor hibakódjából a felirat kulcsa (ismeretlen kódnál az általános). */
export function bassJointErrorKey(code: string): string {
  switch (code) {
    case "NO_POINTS":
    case "TOO_FEW_POINTS":
    case "BAD_POINT":
    case "GRID_MISMATCH":
    case "BAD_PARAMS":
    case "BAD_TARGET":
    case "BUSY":
    case "NOT_IMPLEMENTED":
    case "UNAUTHORIZED":
    case "TIMEOUT":
      return `bj.err.${code}`;
    default:
      return "bj.err.other";
  }
}

/** A választott modell eredménye (a motor `chosen` mezője szerint). */
export function chosenModel(r: AnalysisBassJointResult): BassJointModel | null {
  return r.chosen === "linear_phase" ? r.linear_phase : r.min_phase;
}

export function eqModeForChosen(chosen: AnalysisBassJointResult["chosen"]): number {
  return chosen === "linear_phase" ? EQ_MODE_FFT : EQ_MODE_IIR;
}

/** Az EQ-sáv a motor alakjában (`width` a motor alapértéke; RLC BT, x1). */
function toPayload(b: BassJointModel["left"]["bands"][number]): EqBandPayload {
  return { type: b.type, mode: b.mode, slope: b.slope, freq: b.freq, gain: b.gain, q: b.q, width: 4 };
}

export interface EqState {
  bands: EqBandPayload[];
  bandsR: EqBandPayload[];
  eqSplit: boolean;
  preamp: number;
  eqMode: number;
  /** Mély sávok FIR / FFT módban: 0 = pontos, 1 = végig lineáris; null vagy hiányzó: a motor nem ismeri */
  eqLowBands?: 0 | 1 | null;
  eqOn: boolean;
  /** A konvolver és az EQ kizárja egymást: az EQ bekapcsolása a konvolvert kikapcsolja, a „Vissza” visszakapcsolja. */
  convOn: boolean;
}

export interface BassJointPlan {
  bandsL: EqBandPayload[];
  bandsR: EqBandPayload[];
  preamp: number;
  eqMode: number;
  /**
   * A lineáris fázisú javaslat számítása minden sávot a kernelben hagy, ezért „Végig lineáris” mély sávokkal igaz (1);
   * null: a javaslat nem nyúl hozzá.
   */
  eqLowBands: 1 | null;
  /** A „Mély sávok” beállítás a javaslattal „Végig lineáris”-ra vált. */
  lowBandsChange: boolean;
  /** Ennyi meglévő sáv esik a sáv felső határára vagy alá csatornánként (ezek helyére jön a javaslat). */
  replacedL: number;
  replacedR: number;
  /** Ennyi meglévő sáv marad (a határ fölött). */
  keptL: number;
  keptR: number;
  /** Az EQ módja megváltozik (a teljes EQ-ra hat, a sáv fölötti szobakorrekcióra is). */
  modeChanges: boolean;
  /** Az EQ ki van kapcsolva: az alkalmazás bekapcsolja. */
  turnsEqOn: boolean;
  /** A konvolver be van kapcsolva: az EQ bekapcsolása kikapcsolja. */
  turnsConvOff: boolean;
  /** A csatornánkénti 32-es keret túllépése (ekkor nem alkalmazható). */
  overLimit: boolean;
  /** A javaslat új sávjainak száma a két csatornán együtt. 0-nál nincs mit alkalmazni. */
  newBands: number;
  /** A sáv felső határa (Hz): ez alatt vannak a javaslat sávjai. */
  fHi: number;
}

/** Nincs mit alkalmazni: a javaslatban egyik csatornán sincs sáv, és az előerősítés sem változik. */
export function planIsEmpty(p: Pick<BassJointPlan, "newBands">, r: AnalysisBassJointResult): boolean {
  const m = chosenModel(r);
  return p.newBands === 0 && (!m || Math.abs(m.preamp_db) < 0.05);
}

/**
 * Az alkalmazás terve: a határ (f_hi) fölötti meglévő sávok maradnak, alatta a javaslat. Az előerősítés a mostani és
 * a javaslaté közül a kisebb (a javaslat emelése ne vezéreljen túl, a meglévő tartalék se csökkenjen).
 */
export function planBassJointApply(r: AnalysisBassJointResult, cur: EqState): BassJointPlan | null {
  const m = chosenModel(r);
  if (!m) return null;
  const curL = cur.bands;
  const curR = cur.eqSplit ? cur.bandsR : cur.bands;
  const above = (b: EqBandPayload) => b.freq > r.f_hi;
  const keepL = curL.filter(above).map((b) => ({ ...b }));
  const keepR = curR.filter(above).map((b) => ({ ...b }));
  const bandsL = [...m.left.bands.map(toPayload), ...keepL];
  const bandsR = [...m.right.bands.map(toPayload), ...keepR];
  const eqMode = eqModeForChosen(r.chosen);
  const eqLowBands = eqMode === EQ_MODE_FFT && typeof cur.eqLowBands === "number" ? 1 : null;
  return {
    bandsL,
    bandsR,
    preamp: Math.min(cur.preamp, m.preamp_db),
    eqMode,
    eqLowBands,
    lowBandsChange: eqLowBands === 1 && cur.eqLowBands === 0,
    replacedL: curL.length - keepL.length,
    replacedR: curR.length - keepR.length,
    keptL: keepL.length,
    keptR: keepR.length,
    modeChanges: eqMode !== cur.eqMode,
    turnsEqOn: !cur.eqOn,
    turnsConvOff: cur.convOn,
    overLimit: bandsL.length > EQ_MAX_BANDS || bandsR.length > EQ_MAX_BANDS,
    newBands: m.left.bands.length + m.right.bands.length,
    fHi: r.f_hi,
  };
}

function sameBands(a: readonly EqBandPayload[], b: readonly EqBandPayload[]): boolean {
  if (a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) {
    const x = a[i];
    const y = b[i];
    if (!x || !y) return false;
    if (
      x.type !== y.type ||
      Math.abs(x.freq - y.freq) > 0.01 ||
      Math.abs(x.gain - y.gain) > 0.01 ||
      Math.abs(x.q - y.q) > 0.001
    )
      return false;
  }
  return true;
}

/**
 * Az alkalmazás felirata a motor tükréből (`cur`), nem az alkalmazás tényéből:
 * - `active`: az EQ bekapcsolt, egyezik az alkalmazott tervvel, és a sávhatár alatt ténylegesen van legalább 1 sáv;
 * - `none`: egyezik, de a sávhatár alatt nincs sáv (nincs mit állítani, hogy „él”);
 * - `changed`: az EQ azóta megváltozott (vagy ki van kapcsolva).
 */
export type AppliedState = "active" | "none" | "changed";

export function appliedState(
  plan: Pick<BassJointPlan, "bandsL" | "bandsR" | "eqMode" | "fHi"> & Partial<Pick<BassJointPlan, "eqLowBands">>,
  cur: EqState
): AppliedState {
  const same =
    cur.eqOn &&
    cur.eqSplit &&
    cur.eqMode === plan.eqMode &&
    !(plan.eqLowBands === 1 && cur.eqLowBands === 0) &&
    sameBands(cur.bands, plan.bandsL) &&
    sameBands(cur.bandsR, plan.bandsR);
  if (!same) return "changed";
  const below = (b: EqBandPayload) => b.freq <= plan.fHi;
  return cur.bands.some(below) || cur.bandsR.some(below) ? "active" : "none";
}

/** A kihagyásos ellenőrzés javulási küszöbe (dB): ez alatt a felirat nem mondja, hogy javít. */
export const LOO_IMPROVE_DB = 0.1;

/**
 * A kihagyásos ellenőrzés felirata a motor eredményéből (`mean_change_db` < 0 = javulás):
 * - `improves`: a motor elfogadta, és az átlagos javulás legalább 0,1 dB;
 * - `neutral`: elfogadta, de az átlagos változás 0,1 dB-en belül van („nem változik”);
 * - `fail`: a motor nem fogadta el, vagy átlagban romlik.
 */
export function looVerdict(loo: BassJointModel["loo"]): "improves" | "neutral" | "fail" {
  const mean = loo.mean_change_db;
  if (!loo.passed || !Number.isFinite(mean) || mean >= LOO_IMPROVE_DB) return "fail";
  return mean <= -LOO_IMPROVE_DB ? "improves" : "neutral";
}

/** A görbék tartománya (5 dB-re kerekítve, legalább 30 dB). */
export function bassJointYRange(r: AnalysisBassJointResult): [number, number] {
  let lo = Infinity;
  let hi = -Infinity;
  for (const m of [r.min_phase, r.linear_phase]) {
    if (!m) continue;
    for (const p of m.points)
      for (const v of [...p.before_db, ...p.after_db])
        if (Number.isFinite(v)) {
          lo = Math.min(lo, v);
          hi = Math.max(hi, v);
        }
  }
  if (!Number.isFinite(lo)) return [-30, 10];
  lo = Math.floor((lo - 2) / 5) * 5;
  hi = Math.ceil((hi + 2) / 5) * 5;
  if (hi - lo < 30) lo = hi - 30;
  return [lo, hi];
}

/** A célgörbe a görbék szintjéhez igazítva (a motor a szintkülönbséget külön kezeli; a cél csak alakot ad). */
export function alignedTarget(r: AnalysisBassJointResult, m: BassJointModel): number[] {
  let sum = 0;
  let n = 0;
  for (const p of m.points)
    for (let k = 0; k < r.target_db.length && k < p.after_db.length; k++) {
      const a = p.after_db[k] ?? NaN;
      const tg = r.target_db[k] ?? NaN;
      if (Number.isFinite(a) && Number.isFinite(tg)) {
        sum += a - tg;
        n++;
      }
    }
  const off = n ? sum / n : 0;
  return r.target_db.map((v) => v + off);
}

/**
 * L4: összeg-mérés (caps „measure_sum”): `start_measurement` `channel: "sum"`, `verify: true` – a két hangszóró
 * együtt, csatornánként a mérési szint −6 dB-jével (a motor halkítja). Az összevetés szintre igazít, így ez a −6 dB és
 * a mikrofon abszolút szintje nem számít bele.
 */
export const MEASURE_SUM_CAP = "measure_sum";
/** Az összevetés sávja (Hz); a motor kérésének sávjával metszve. */
export const SUM_CHECK_F_LO = 20;
export const SUM_CHECK_F_HI = 250;
/** Ennyivel (dB) rosszabb mért maradék hibánál jön a figyelmeztetés. */
export const SUM_CHECK_WARN_DB = 1.5;
/** Ennyi rácspont kell legalább az összevetéshez. */
export const SUM_CHECK_MIN_POINTS = 5;
/** Az összeg-mérés legfeljebb ennyi ideig várhat (a sweep, a lecsengés és a kiértékelés). */
export const SUM_CHECK_TIMEOUT_MS = 90000;

export function hasMeasureSumCap(caps: readonly string[]): boolean {
  return caps.includes(MEASURE_SUM_CAP);
}

/** dB-görbe értéke f-nél, lineáris interpolációval log f-ben; a görbén kívül NaN. */
export function interpLogDb(freqs: readonly number[], dbs: readonly number[], f: number): number {
  const n = Math.min(freqs.length, dbs.length);
  if (n === 0 || !(f > 0)) return NaN;
  const f0 = freqs[0] ?? NaN;
  const fn = freqs[n - 1] ?? NaN;
  if (!(f >= f0 && f <= fn)) return NaN;
  let lo = 0;
  let hi = n - 1;
  while (hi - lo > 1) {
    const mid = (lo + hi) >> 1;
    if ((freqs[mid] ?? NaN) <= f) lo = mid;
    else hi = mid;
  }
  const fa = freqs[lo] ?? NaN;
  const fb = freqs[hi] ?? NaN;
  const a = dbs[lo] ?? NaN;
  const b = dbs[hi] ?? NaN;
  if (!(fb > fa)) return a;
  const t = (Math.log(f) - Math.log(fa)) / (Math.log(fb) - Math.log(fa));
  return a + (b - a) * t;
}

export interface SumCheckComparison {
  /** A hallgatóhely (az elemzés első pontja). */
  pointId: number;
  fLo: number;
  fHi: number;
  /** A felhasznált rácspontok száma. */
  n: number;
  /** A mért és az előrejelzett görbe eltérése, szintre igazítva (RMS, dB). */
  deviationRmsDb: number;
  /** A mért görbe eltérése a céltól, szintre igazítva (RMS, dB). */
  measuredResidualDb: number;
  /** Az előrejelzett görbe eltérése a céltól, szintre igazítva (RMS, dB). */
  predictedResidualDb: number;
  /** A pontok közti szórás az előrejelzésben (tájékoztatás; RMS a frekvenciák fölött; 1 pontnál null). */
  spreadDb: number | null;
  /** A mért maradék több mint SUM_CHECK_WARN_DB-lel rosszabb az előrejelzettnél. */
  worse: boolean;
}

/** Szintre igazított eltérés RMS-e (az átlagos különbséget levonva). */
function alignedRms(a: readonly number[], b: readonly number[]): number {
  const n = a.length;
  let mean = 0;
  for (let i = 0; i < n; i++) mean += (a[i] ?? 0) - (b[i] ?? 0);
  mean /= n;
  let ss = 0;
  for (let i = 0; i < n; i++) {
    const d = (a[i] ?? 0) - (b[i] ?? 0) - mean;
    ss += d * d;
  }
  return Math.sqrt(ss / n);
}

/**
 * L4: az összeg-mérés összevetése az előrejelzéssel. Az előrejelzés a választott modell első pontjának (a
 * hallgatóhelynek) `after_db` görbéje, a mérés a `verify_measured_dbs` (a mérés `freqs` rácsán, a motor rácsára
 * interpolálva). Mindkettő szintre igazítva; null, ha nincs elég közös rácspont.
 */
export function compareSumCheck(
  r: AnalysisBassJointResult,
  m: BassJointModel,
  freqs: readonly number[],
  measuredDb: readonly number[],
): SumCheckComparison | null {
  const pid = r.point_ids[0];
  const pt = m.points.find((p) => p.point_id === pid) ?? m.points[0];
  if (!pt) return null;
  const fLo = Math.max(SUM_CHECK_F_LO, r.f_lo);
  const fHi = Math.min(SUM_CHECK_F_HI, r.f_hi);
  const meas: number[] = [];
  const pred: number[] = [];
  const tgt: number[] = [];
  const idx: number[] = [];
  for (let k = 0; k < r.freq.length; k++) {
    const f = r.freq[k] ?? NaN;
    if (!(f >= fLo && f <= fHi)) continue;
    const p = pt.after_db[k] ?? NaN;
    const t = r.target_db[k] ?? NaN;
    const x = interpLogDb(freqs, measuredDb, f);
    if (!Number.isFinite(p) || !Number.isFinite(t) || !Number.isFinite(x)) continue;
    meas.push(x);
    pred.push(p);
    tgt.push(t);
    idx.push(k);
  }
  if (meas.length < SUM_CHECK_MIN_POINTS) return null;
  const deviationRmsDb = alignedRms(meas, pred);
  const measuredResidualDb = alignedRms(meas, tgt);
  const predictedResidualDb = alignedRms(pred, tgt);
  let spreadDb: number | null = null;
  if (m.points.length >= 2) {
    let ss = 0;
    let nk = 0;
    for (const k of idx) {
      const vals = m.points.map((p) => p.after_db[k] ?? NaN).filter((v) => Number.isFinite(v));
      if (vals.length < 2) continue;
      const mu = vals.reduce((s, v) => s + v, 0) / vals.length;
      ss += vals.reduce((s, v) => s + (v - mu) * (v - mu), 0) / vals.length;
      nk++;
    }
    if (nk > 0) spreadDb = Math.sqrt(ss / nk);
  }
  return {
    pointId: pt.point_id,
    fLo,
    fHi,
    n: meas.length,
    deviationRmsDb,
    measuredResidualDb,
    predictedResidualDb,
    spreadDb,
    worse: measuredResidualDb > predictedResidualDb + SUM_CHECK_WARN_DB,
  };
}

/** Az „Alkalmaz” előtti EQ-állapot (pillanatkép) a „Vissza” gombhoz, a böngésző tárolójában. */
export const BASS_JOINT_UNDO_STORAGE_KEY = "aq5.bassJointUndo";

export interface BassJointUndo {
  before: EqState;
  /** Az alkalmazott terv (a „még él-e” felirathoz). */
  applied: Pick<BassJointPlan, "bandsL" | "bandsR" | "eqMode" | "preamp" | "fHi"> &
    Partial<Pick<BassJointPlan, "eqLowBands">>;
}

function isBand(b: unknown): b is EqBandPayload {
  const o = b as Record<string, unknown>;
  return (
    !!o &&
    ["type", "mode", "slope", "freq", "gain", "q", "width"].every((k) => typeof o[k] === "number" && Number.isFinite(o[k]))
  );
}

function isEqState(s: unknown): s is EqState {
  const o = s as Record<string, unknown>;
  return (
    !!o &&
    Array.isArray(o.bands) &&
    o.bands.every(isBand) &&
    Array.isArray(o.bandsR) &&
    o.bandsR.every(isBand) &&
    typeof o.eqSplit === "boolean" &&
    typeof o.preamp === "number" &&
    typeof o.eqMode === "number" &&
    typeof o.eqOn === "boolean" &&
    typeof o.convOn === "boolean"
  );
}

export function readBassJointUndo(): BassJointUndo | null {
  try {
    const raw = localStorage.getItem(BASS_JOINT_UNDO_STORAGE_KEY);
    if (!raw) return null;
    const s = JSON.parse(raw) as { v?: number; before?: unknown; applied?: Record<string, unknown> };
    if (!s || s.v !== 1 || !isEqState(s.before) || !s.applied) return null;
    const a = s.applied;
    if (
      !Array.isArray(a.bandsL) ||
      !a.bandsL.every(isBand) ||
      !Array.isArray(a.bandsR) ||
      !a.bandsR.every(isBand) ||
      typeof a.eqMode !== "number" ||
      typeof a.preamp !== "number" ||
      typeof a.fHi !== "number"
    )
      return null;
    return {
      before: s.before,
      applied: {
        bandsL: a.bandsL as EqBandPayload[],
        bandsR: a.bandsR as EqBandPayload[],
        eqMode: a.eqMode,
        ...(a.eqLowBands === 1 ? { eqLowBands: 1 as const } : {}),
        preamp: a.preamp,
        fHi: a.fHi as number,
      },
    };
  } catch {
    return null;
  }
}

export function writeBassJointUndo(u: BassJointUndo | null): void {
  try {
    if (u) localStorage.setItem(BASS_JOINT_UNDO_STORAGE_KEY, JSON.stringify({ v: 1, ...u }));
    else localStorage.removeItem(BASS_JOINT_UNDO_STORAGE_KEY);
  } catch {
    // tároló nélkül a visszavonás csak a munkamenetig él
  }
}
