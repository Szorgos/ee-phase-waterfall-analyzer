/**
 * 2.1 mélynyomó-illesztés (A út, L3): tiszta segédfüggvények, állandók, kérésépítés, tekerőgomb-szögek és
 * grafikon-tartomány. A számítás a motorban fut (`include/room/sub_align.hpp`); itt csak protokoll-összerakás és
 * megjelenítési leképezés van.
 */

import type {
  AnalysisSubAlignPolarityResult,
  AnalysisSubAlignResult,
  ClientMessage,
  SubAlignProposal,
  SubAlignSlope,
} from "@/ws/protocol";
import type { RoomTargetModel } from "@/store/toolsStore";

/** A motor `state.caps` tömbjében lévő képesség neve. */
export const SUB_ALIGN_CAP = "sub_align";

export function hasSubAlignCap(caps: readonly string[]): boolean {
  return caps.includes(SUB_ALIGN_CAP);
}

/** Felső vágási korlát határai és lépésköze (Hz; motor: kSubAlignReqMinMaxHz .. kSubAlignReqMaxMaxHz). */
export const SUB_ALIGN_MIN_MAX_HZ = 40;
export const SUB_ALIGN_MAX_MAX_HZ = 120;
export const SUB_ALIGN_DEFAULT_MAX_HZ = 70;
export const SUB_ALIGN_STEP_HZ = 5;

/** A mélynyomón választható meredekségek (dB/oktáv). */
export const SUB_ALIGN_SLOPES: readonly SubAlignSlope[] = [12, 24, 48];

/** Időkorlát a `sub_align` és `sub_align_polarity` számításra (ms). */
export const SUB_ALIGN_TIMEOUT_MS = 30_000;

/** A felső határ 5 Hz-es lépésre és a [40, 120] Hz tartományba szorítása. */
export function clampSubAlignMaxHz(hz: number): number {
  if (!Number.isFinite(hz)) return SUB_ALIGN_DEFAULT_MAX_HZ;
  const stepped = Math.round(hz / SUB_ALIGN_STEP_HZ) * SUB_ALIGN_STEP_HZ;
  return Math.max(SUB_ALIGN_MIN_MAX_HZ, Math.min(SUB_ALIGN_MAX_MAX_HZ, stepped));
}

export interface SubAlignRequestParams {
  maxHz: number;
  hasSlopeSwitch: boolean;
  availableSlopes: readonly SubAlignSlope[];
  currentSlope: SubAlignSlope;
  target?: RoomTargetModel;
  targetBassDb?: number;
  targetTrebleDb?: number;
  targetKneeHz?: number;
}

/** `analysis_request` `kind: "sub_align"` üzenet összeállítása a motor szabályai szerint. */
export function buildSubAlignRequest(req: string, p: SubAlignRequestParams): Extract<ClientMessage, { type: "analysis_request"; kind: "sub_align" }> {
  const max_hz = clampSubAlignMaxHz(p.maxHz);
  const slopes = p.hasSlopeSwitch
    ? SUB_ALIGN_SLOPES.filter((s) => p.availableSlopes.includes(s))
    : [];
  const msg: Extract<ClientMessage, { type: "analysis_request"; kind: "sub_align" }> = {
    type: "analysis_request",
    kind: "sub_align",
    req,
    max_hz,
  };
  if (p.hasSlopeSwitch && slopes.length > 0) {
    msg.sub_slopes = slopes;
    msg.current_slope_db_per_oct = p.currentSlope;
  }
  if (p.target) msg.target = p.target;
  if (typeof p.targetBassDb === "number" && Number.isFinite(p.targetBassDb)) msg.target_bass_db = p.targetBassDb;
  if (typeof p.targetTrebleDb === "number" && Number.isFinite(p.targetTrebleDb)) msg.target_treble_db = p.targetTrebleDb;
  if (typeof p.targetKneeHz === "number" && Number.isFinite(p.targetKneeHz)) msg.target_knee_hz = p.targetKneeHz;
  return msg;
}

/** `analysis_request` `kind: "sub_align_polarity"` üzenet összeállítása. */
export function buildSubAlignPolarityRequest(
  req: string,
  crossoverHz: number
): Extract<ClientMessage, { type: "analysis_request"; kind: "sub_align_polarity" }> {
  const fc = Number.isFinite(crossoverHz) ? Math.max(20, Math.min(250, Math.round(crossoverHz * 10) / 10)) : SUB_ALIGN_DEFAULT_MAX_HZ;
  return {
    type: "analysis_request",
    kind: "sub_align_polarity",
    req,
    crossover_hz: fc,
  };
}

/** A javaslat nevének fordítási kulcsa (az átadó kötelező eltérése a rajztól: nincs „Kímélő”). */
export function proposalTitleKey(id: string): string {
  if (id === "recommended") return "subalign.prop.recommended";
  if (id === "alt_low") return "subalign.prop.altLow";
  if (id === "alt_high") return "subalign.prop.altHigh";
  return "subalign.prop.recommended";
}

/** A javaslat indokának fordítási kulcsa (nincs „kevesebb munka a kis hangszóróknak”). */
export function proposalReasonKey(id: string): string {
  if (id === "recommended") return "subalign.prop.recommendedReason";
  if (id === "alt_low") return "subalign.prop.altLowReason";
  if (id === "alt_high") return "subalign.prop.altHighReason";
  return "subalign.prop.recommendedReason";
}

export type GainDirection = "keep" | "slight_down" | "down" | "slight_up" | "up";

/** A hangerő-tekerőgomb szöveges iránya a motor `sub_gain_delta_db` értékéből. */
export function gainDirection(deltaDb: number): GainDirection {
  if (!Number.isFinite(deltaDb) || Math.abs(deltaDb) < 0.5) return "keep";
  if (deltaDb <= -3) return "down";
  if (deltaDb < 0) return "slight_down";
  if (deltaDb >= 3) return "up";
  return "slight_up";
}

/** A hangerő-tekerőgomb feliratának kulcsa. */
export function gainDirectionKey(deltaDb: number): string {
  switch (gainDirection(deltaDb)) {
    case "keep":
      return "subalign.knob.gainKeep";
    case "slight_down":
      return "subalign.knob.gainSlightDown";
    case "down":
      return "subalign.knob.gainDown";
    case "slight_up":
      return "subalign.knob.gainSlightUp";
    case "up":
      return "subalign.knob.gainUp";
  }
}

/**
 * Tekerőgomb-szög (−130° .. +130°) a vágási frekvenciához (40–160 Hz log-skálán).
 * A rajz gombjai −130°-tól +130°-ig járnak.
 */
export function freqKnobAngle(hz: number, minHz = 40, maxHz = 160): number {
  const clamped = Math.max(minHz, Math.min(maxHz, Number.isFinite(hz) ? hz : 70));
  const t = Math.log(clamped / minHz) / Math.log(maxHz / minHz);
  return -130 + t * 260;
}

/** Tekerőgomb-szög (−130° .. +130°) a hangerő-eltéréshez (−12 .. +6 dB; 0 dB = 0°). */
export function gainKnobAngle(deltaDb: number): number {
  const clamped = Math.max(-12, Math.min(6, Number.isFinite(deltaDb) ? deltaDb : 0));
  return (clamped / 12) * 110;
}

/** Tekerőgomb-szög a meredekség-kapcsolóhoz (12 → −75°, 24 → 0°, 48 → +75°). */
export function slopeKnobAngle(slope: number): number {
  if (slope >= 48) return 75;
  if (slope >= 24) return 0;
  return -75;
}

/**
 * A motor a görbéket a felvétel abszolút szintjén adja, a célt viszont 0 dB körül. A választott javaslat (vagy javaslat
 * nélkül a kiindulás) illesztett eltolását levonva minden görbe a célhoz viszonyított szintre kerül.
 */
export function levelToTarget(
  res: AnalysisSubAlignResult,
  prop: SubAlignProposal | null,
  pol: AnalysisSubAlignPolarityResult | null = null
): { res: AnalysisSubAlignResult; prop: SubAlignProposal | null; pol: AnalysisSubAlignPolarityResult | null } {
  const off = prop?.offset_db ?? res.baseline_offset_db ?? 0;
  if (!Number.isFinite(off) || off === 0) return { res, prop, pol };
  const down = (a: number[]) => a.map((v) => v - off);
  const opt = (a: number[] | undefined) => (a ? down(a) : undefined);
  return {
    res: { ...res, sat_db: opt(res.sat_db), sub_db: opt(res.sub_db), baseline_energy_sum_db: down(res.baseline_energy_sum_db) },
    prop: prop && { ...prop, energy_sum_db: down(prop.energy_sum_db), band_best_db: down(prop.band_best_db), band_worst_db: down(prop.band_worst_db) },
    pol: pol && { ...pol, together_0_db: opt(pol.together_0_db), together_180_db: opt(pol.together_180_db) },
  };
}

/** A 4. lépés grafikonjának függőleges skálája (5 dB-re kerekítve, legalább 25 dB átfogással). */
export function subAlignYRange(
  res: AnalysisSubAlignResult,
  prop: SubAlignProposal | null
): [number, number] {
  let lo = Infinity;
  let hi = -Infinity;
  const scan = (arr: readonly number[] | undefined) => {
    if (!arr) return;
    for (const v of arr) {
      if (!Number.isFinite(v)) continue;
      if (v < lo) lo = v;
      if (v > hi) hi = v;
    }
  };
  scan(res.target_db);
  scan(res.sat_db);
  scan(res.sub_db);
  if (prop) {
    scan(prop.energy_sum_db);
    scan(prop.band_best_db);
    scan(prop.band_worst_db);
  } else {
    scan(res.baseline_energy_sum_db);
  }
  if (!Number.isFinite(lo) || !Number.isFinite(hi)) return [-30, 8];
  const a = Math.max(-35, Math.floor((lo - 3) / 5) * 5);
  const b = Math.min(20, Math.ceil((hi + 4) / 5) * 5);
  return b - a >= 25 ? [a, b] : [Math.min(a, b - 25), b];
}

export interface VerifyVerdict {
  kind: "ok" | "switch180" | "undecided";
  diffAbsDb: number;
  recommendedPhase: "0" | "180";
}

/** Az 5. lépés egyértelmű eredménye a `sub_align_polarity` válaszából. */
export function polarityVerdict(pol: AnalysisSubAlignPolarityResult): VerifyVerdict {
  const diffAbsDb = Math.abs(pol.diff_db);
  if (pol.decision === "deg180") {
    return { kind: "switch180", diffAbsDb, recommendedPhase: "180" };
  }
  if (pol.decision === "deg0") {
    return { kind: "ok", diffAbsDb, recommendedPhase: "0" };
  }
  return { kind: "undecided", diffAbsDb, recommendedPhase: "0" };
}

/** A 2.1 illesztés hibakódjainak fordítási kulcsa (vagy null, ha a `roomMeasureErrorText` kezeli). */
export function subAlignErrorKey(code: string, stepId?: string): string | null {
  if (stepId === "sub_align_isolation" || code === "sub_still_playing" || code === "mains_still_playing" || code === "too_noisy") {
    if (code === "sub_still_playing") return "subalign.err.subStillPlaying";
    if (code === "mains_still_playing") return "subalign.err.mainsStillPlaying";
    if (code === "too_noisy") return "subalign.err.tooNoisy";
  }
  switch (code) {
    case "LEVEL_CHECK_REQUIRED":
      return "subalign.err.levelCheckRequired";
    case "ENV_CHANGED":
      return "subalign.err.envChanged";
    case "NO_POINTS":
      return "subalign.err.noPoints";
    case "BUSY":
      return "subalign.err.busy";
    case "BAD_PARAMS":
      return "subalign.err.badParams";
    case "ANALYSIS_FAILED":
      return "subalign.err.analysisFailed";
    case "TIMEOUT":
      return "subalign.err.timeout";
    case "NOT_SENT":
      return "subalign.err.notSent";
    case "NO_SIGNAL":
      return "subalign.err.noSignal";
    default:
      return null;
  }
}
