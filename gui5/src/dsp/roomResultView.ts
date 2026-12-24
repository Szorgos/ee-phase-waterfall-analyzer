import { computeRoomCorrectedCurve } from "@/dsp/roomMath";
import type { MeasurementResultMessage } from "@/ws/protocol";

/**
 * G4-1: a Mérés „Eredmény” oldalának adatai. Minden görbe a motor `measurement_result` tömbjeiből jön; az „Utána”
 * görbe a motor javasolt szűrőivel SZÁMÍTOTT (a meglévő `computeRoomCorrectedCurve`), nem visszamért.
 */
export type ResultSide = "left" | "right" | "both";

export interface ResultSideCurves {
  before: readonly number[];
  after: readonly number[];
}

export interface RoomResultView {
  freqs: readonly number[];
  target: readonly number[];
  /** Külön bal és jobb görbe (ha a mérés mindkét oldalt tartalmazza); különben csak `single`. */
  left: ResultSideCurves | null;
  right: ResultSideCurves | null;
  single: ResultSideCurves | null;
  /** Az eltérés számításának sávja (Hz). */
  bandLo: number;
  bandHi: number;
}

/** Az eltérés felső határa: fölötte a mikrofon iránya és helye többet számít, mint a szoba. */
export const RESULT_DEVIATION_HI_HZ = 16000;

const sameLen = (a: unknown, n: number): a is number[] => Array.isArray(a) && a.length === n;

/**
 * Az Eredmény oldal görbéi. `splitMode`: a korrekció oldalanként külön szűrőkkel készül (a felület „osztott” módja).
 * Ha a mérésben nincs használható görbe, null.
 */
export function buildRoomResultView(result: MeasurementResultMessage, splitMode: boolean): RoomResultView | null {
  const freqs = result.freqs;
  if (!Array.isArray(freqs) || freqs.length < 2) return null;
  const n = freqs.length;
  if (!sameLen(result.target_dbs, n)) return null;
  const lo = Number(result.speaker_low_cutoff_hz);
  const bandLo = Number.isFinite(lo) && lo > 0 ? Math.min(200, Math.max(20, lo)) : 40;
  const base = { freqs, target: result.target_dbs, bandLo, bandHi: RESULT_DEVIATION_HI_HZ };

  const hasLr = result.channel === "both" && sameLen(result.measured_left_dbs, n) && sameLen(result.measured_right_dbs, n);
  if (hasLr) {
    const split = splitMode && Array.isArray(result.bands_left) && Array.isArray(result.bands_right);
    const bandsL = split ? result.bands_left! : (result.bands ?? []);
    const bandsR = split ? result.bands_right! : (result.bands ?? []);
    const l = result.measured_left_dbs as number[];
    const r = result.measured_right_dbs as number[];
    const afterL = computeRoomCorrectedCurve(l, bandsL, freqs);
    const afterR = computeRoomCorrectedCurve(r, bandsR, freqs);
    // Ha a korrigált görbe nem számítható, nincs oldal: az Előtte görbét nem adjuk ki Utána görbeként
    if (!afterL || !afterR) return null;
    return { ...base, left: { before: l, after: afterL }, right: { before: r, after: afterR }, single: null };
  }
  if (!sameLen(result.measured_dbs, n)) return null;
  const after = computeRoomCorrectedCurve(result.measured_dbs, result.bands ?? [], freqs);
  if (!after) return null;
  return { ...base, left: null, right: null, single: { before: result.measured_dbs, after } };
}

/** A választható oldalak: külön bal és jobb csak akkor, ha a mérés mindkettőt tartalmazza. */
export function resultSides(view: RoomResultView): ResultSide[] {
  return view.left && view.right ? ["left", "right", "both"] : [];
}

/**
 * Átlagos eltérés a céltól (dB): a görbe és a cél különbségének abszolút értéke, a rács pontjain átlagolva a
 * `bandLo`–`bandHi` sávban. A rács logaritmikus, így minden oktáv egyforma súllyal számít. Ha a sávban nincs pont, null.
 */
export function meanDeviationDb(
  freqs: readonly number[],
  curve: readonly number[],
  target: readonly number[],
  bandLo: number,
  bandHi: number
): number | null {
  let sum = 0;
  let count = 0;
  for (let i = 0; i < freqs.length; i++) {
    const f = freqs[i]!;
    if (f < bandLo || f > bandHi) continue;
    const d = curve[i]! - target[i]!;
    if (!Number.isFinite(d)) continue;
    sum += Math.abs(d);
    count++;
  }
  return count > 0 ? sum / count : null;
}

/** Az oldalhoz tartozó eltérés előtte és utána; „mindkettő” állásban a két oldal átlaga. */
export function sideDeviation(view: RoomResultView, side: ResultSide): { before: number; after: number } | null {
  const one = (c: ResultSideCurves | null) => {
    if (!c) return null;
    const b = meanDeviationDb(view.freqs, c.before, view.target, view.bandLo, view.bandHi);
    const a = meanDeviationDb(view.freqs, c.after, view.target, view.bandLo, view.bandHi);
    return b === null || a === null ? null : { before: b, after: a };
  };
  if (view.single) return one(view.single);
  if (side === "left") return one(view.left);
  if (side === "right") return one(view.right);
  const l = one(view.left);
  const r = one(view.right);
  return l && r ? { before: (l.before + r.before) / 2, after: (l.after + r.after) / 2 } : null;
}

/** A szobarajz mért görbéi: oldalanként, ha a mérésben megvan; különben a mért csatorna vagy a közös görbe. */
export function roomPlanMeasured(
  result: MeasurementResultMessage,
  labels: Record<"left" | "right" | "both", string>
): Partial<Record<"left" | "right" | "both", { label: string; freqs: number[]; db: number[] }>> | undefined {
  const freqs = result.freqs;
  if (!Array.isArray(freqs) || freqs.length < 2) return undefined;
  const n = freqs.length;
  const out: Partial<Record<"left" | "right" | "both", { label: string; freqs: number[]; db: number[] }>> = {};
  const put = (k: "left" | "right" | "both", db: unknown) => {
    if (sameLen(db, n)) out[k] = { label: labels[k], freqs, db };
  };
  if (result.channel === "left") put("left", result.measured_dbs);
  else if (result.channel === "right") put("right", result.measured_dbs);
  else {
    put("both", result.measured_dbs);
    put("left", result.measured_left_dbs);
    put("right", result.measured_right_dbs);
  }
  return Object.keys(out).length > 0 ? out : undefined;
}