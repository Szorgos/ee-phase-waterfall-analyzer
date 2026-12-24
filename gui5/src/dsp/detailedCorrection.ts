/**
 * Részletes korrekció: a motor `analysis_result` (`kind: "detailed_correction"`) válaszának ellenőrzése és a belőle
 * kiírt számok. A szűrőt és az ajánlást a motor számolja (include/room/detailed_eq.hpp, detailed_json.hpp); a felület
 * csak kér, megjelenít, menti a szűrőfájlt (`measurement_ir_save` `variant`) és betölti a Convolverbe.
 */
import { interpLogDb } from "@/dsp/bassJoint";
import { meanDeviationDb, type ResultSideCurves, type RoomResultView } from "@/dsp/roomResultView";
import type { GuardZone, MeasurementResultMessage } from "@/ws/protocol";

/** A motor képessége (`state.caps`): e nélkül az Eredmény oldal a korábbi. */
export const ROOM_DETAILED_CAP = "room_detailed";
/** Ennyi mérési ponttól kérhető (a motor kDetailedMinPoints állandója). */
export const DETAILED_MIN_POINTS = 3;

export type CorrectionChoice = "simple" | "detailed";
export type DetailedAdvice = "none" | "simple" | "detailed";
export const DETAILED_REASONS = [
  "phone_mic",
  "noisy",
  "too_few_points",
  "already_close",
  "no_gain",
  "peaks_remain",
  "not_better",
  "has_dips",
] as const;
export type DetailedReason = (typeof DETAILED_REASONS)[number];

/** Eltérés a céltól (RMS, dB): zúgó csúcsok, gödrök, mély együtt (45–300 Hz), 300 Hz – 8 kHz. */
export type DetailedError = readonly [peaks: number, dips: number, bass: number, mid: number];
export interface DetailedLooRow {
  pointId: number;
  none: DetailedError;
  simple: DetailedError;
  detailed: DetailedError;
}

export interface DetailedCorrection {
  freqs: number[];
  filterLeft: number[];
  filterRight: number[];
  /** Az összes pont együtt (`point_id` 0): csak a megmaradó haszon arányához. */
  own: DetailedLooRow | null;
  /** Kihagyott pontonként; üres, ha kevés a pont. */
  loo: DetailedLooRow[];
  guardZones: GuardZone[];
  skippedDips: number[];
  /** Ennyivel halkabb a Részletes szűrőfájl (dB, pozitív). */
  gainCostDb: number;
  advice: DetailedAdvice;
  reasons: DetailedReason[];
}

const finiteList = (v: unknown, n?: number): v is number[] =>
  Array.isArray(v) && (n === undefined || v.length === n) && v.every((x) => typeof x === "number" && Number.isFinite(x));

function parseLoo(v: unknown): DetailedLooRow[] | null {
  if (!Array.isArray(v)) return null;
  const out: DetailedLooRow[] = [];
  for (const r of v as Array<Record<string, unknown>>) {
    if (!r || typeof r.point_id !== "number" || !finiteList(r.none, 4) || !finiteList(r.simple, 4) || !finiteList(r.detailed, 4)) return null;
    out.push({
      pointId: r.point_id,
      none: r.none as unknown as DetailedError,
      simple: r.simple as unknown as DetailedError,
      detailed: r.detailed as unknown as DetailedError,
    });
  }
  return out;
}

/** A védett sávok ellenőrzött listája (a `measurement_result`-ban hiányozhat, a Részletes válaszában üres is lehet). */
export function parseGuardZones(v: unknown): GuardZone[] {
  if (!Array.isArray(v)) return [];
  return (v as GuardZone[]).filter(
    (z) => z && typeof z.lo_hz === "number" && typeof z.hi_hz === "number" && z.lo_hz > 0 && z.hi_hz > z.lo_hz
  );
}

/**
 * A motor válasza ellenőrizve; `null`, ha hibás (ilyenkor nincs kártya, nem kitalált szám). Szűrő nélküli válasznál
 * (telefonos mérés) a görbék üresek.
 */
export function parseDetailedCorrection(raw: unknown): DetailedCorrection | null {
  const d = raw as Record<string, unknown> | null | undefined;
  if (!d || typeof d !== "object" || !finiteList(d.freqs)) return null;
  const n = d.freqs.length;
  if (!finiteList(d.filter_left_dbs, n) || !finiteList(d.filter_right_dbs, n)) return null;
  const loo = parseLoo(d.loo_points);
  if (!loo || !finiteList(d.skipped_dips) || !Array.isArray(d.verdict)) return null;
  const [advice, ...reasons] = d.verdict as string[];
  if (advice !== "none" && advice !== "simple" && advice !== "detailed") return null;
  if (n > 0 && !(typeof d.gain_cost_db === "number" && Number.isFinite(d.gain_cost_db))) return null;
  return {
    freqs: d.freqs,
    filterLeft: d.filter_left_dbs,
    filterRight: d.filter_right_dbs,
    own: loo.find((r) => r.pointId === 0) ?? null,
    loo: loo.filter((r) => r.pointId > 0),
    guardZones: parseGuardZones(d.guard_zones),
    skippedDips: d.skipped_dips,
    gainCostDb: n > 0 ? (d.gain_cost_db as number) : 0,
    advice,
    reasons: DETAILED_REASONS.filter((r) => reasons.includes(r)),
  };
}

/** Van-e belőle választható szűrő: kevés pontnál a motor sem menti. */
export function detailedSelectable(d: DetailedCorrection | null): boolean {
  return d !== null && d.freqs.length > 0 && d.loo.length >= DETAILED_MIN_POINTS;
}

/**
 * „Mennyit ér arrébb ülve”: a kihagyott pontok átlaga a mélyben (45–300 Hz), korrekció nélkül és a kettővel. Mindig a
 * kihagyott pontokból, soha nem a saját pontos (túl szép) értékből. `kept`: a haszon megmaradó része (0–1), vagy null,
 * ha a saját pontokon sincs érdemi haszon.
 */
export function detailedElsewhere(
  d: DetailedCorrection
): { none: number; simple: number; detailed: number; kept: Record<CorrectionChoice, number | null> } | null {
  if (d.loo.length === 0) return null;
  const avg = (k: "none" | "simple" | "detailed") => d.loo.reduce((s, r) => s + r[k][2], 0) / d.loo.length;
  const none = avg("none");
  const simple = avg("simple");
  const detailed = avg("detailed");
  const kept = (k: CorrectionChoice, held: number) => {
    if (!d.own) return null;
    const own = d.own.none[2] - d.own[k][2];
    return own > 0.1 ? Math.min(1, Math.max(0, (none - held) / own)) : null;
  };
  return { none, simple, detailed, kept: { simple: kept("simple", simple), detailed: kept("detailed", detailed) } };
}

/** Az indokló mondat kulcsa: az ajánlást eldöntő ok (a kioltás megjegyzés, nem döntő). */
export function detailedReasonKey(d: DetailedCorrection): string {
  const main = d.reasons.find((r) => r !== "has_dips");
  // Ha a Részletes elvérzett, de az Egyszerű sem segít, egyiket sem ajánljuk
  if ((main === "no_gain" || main === "peaks_remain") && d.advice === "none") return "res.det.why.none";
  return `res.det.why.${main ?? d.advice}`;
}

/** Az Előtte / Utána görbék a Részletes szűrővel (számított, nem visszamért); csak bal + jobb mérésnél. */
export function buildDetailedView(base: RoomResultView, d: DetailedCorrection): RoomResultView | null {
  if (!base.left || !base.right || d.freqs.length < 2) return null;
  const add = (c: ResultSideCurves, filter: readonly number[]): ResultSideCurves => ({
    before: c.before,
    after: c.before.map((v, i) => v + interpLogDb(d.freqs, filter, base.freqs[i]!)),
  });
  return { ...base, left: add(base.left, d.filterLeft), right: add(base.right, d.filterRight) };
}

/** A kártya „a mért helyen” száma: mindig a két oldal együtt, az oldalválasztótól függetlenül. */
export function cardDeviation(view: RoomResultView): { before: number; after: number } | null {
  const curves = view.single ? [view.single] : view.left && view.right ? [view.left, view.right] : [];
  if (curves.length === 0) return null;
  let before = 0;
  let after = 0;
  for (const c of curves) {
    const b = meanDeviationDb(view.freqs, c.before, view.target, view.bandLo, view.bandHi);
    const a = meanDeviationDb(view.freqs, c.after, view.target, view.bandLo, view.bandHi);
    if (b === null || a === null) return null;
    before += b / curves.length;
    after += a / curves.length;
  }
  return { before, after };
}

/** Miért nem kérhető a számítás; `null`: kérhető. A telefonos mérésnél a kártya sem látszik (a hívó dönti el). */
export type DetailedBlock = "offline" | "busy" | "file" | "channel" | "points" | "ir";
export function detailedBlock(s: {
  connected: boolean;
  measuring: boolean;
  fromFile: boolean;
  result: Pick<MeasurementResultMessage, "channel"> | null;
  points: ReadonlyArray<{ has_ir?: boolean }>;
}): DetailedBlock | null {
  if (s.fromFile) return "file";
  if (!s.connected) return "offline";
  if (s.measuring) return "busy";
  if (s.result?.channel !== "both") return "channel";
  if (s.points.length < DETAILED_MIN_POINTS) return "points";
  if (s.points.filter((p) => p.has_ir).length < DETAILED_MIN_POINTS) return "ir";
  return null;
}

/** A kihagyott kioltások (Hz), növekvő sorrendben, az 1/3 oktávon belüliek összevonva (a bal és a jobb oldalé együtt). */
export function mergeDips(...lists: ReadonlyArray<readonly number[] | undefined>): number[] {
  const all = lists.flatMap((l) => l ?? []).filter((f) => Number.isFinite(f) && f > 0).sort((a, b) => a - b);
  const out: number[] = [];
  for (const f of all) if (out.length === 0 || Math.log2(f / out[out.length - 1]!) >= 1 / 3) out.push(f);
  return out;
}
