import type { DecayBand } from "@/dsp/noiseRing";
import type { AnalysisBands, AnalysisDecay, AnalysisKind, AnalysisResultMessage, MeasurementIrChannel } from "@/ws/protocol";

/** A motor képessége (`state.caps`), amely nélkül az `analysis_request` nem küldhető. */
export const ROOM_ANALYSIS_CAP = "room_analysis";
/**
 * R3a: a fázisfajták (phase, group_delay, min_phase, excess, fdw) és a minimálfázisú IR (`variant: "min_phase"`)
 * képessége; nélküle ezek nem küldhetők (a régebbi motor nem ismeri őket).
 */
export const ROOM_PHASE_CAP = "room_phase";

/** R3a: a fázisfajták (rögzített ablakkal vagy a teljes IR-ből) */
export const PHASE_KINDS: readonly AnalysisKind[] = ["phase", "group_delay", "min_phase", "excess"];

export function isPhaseKind(kind: AnalysisKind): boolean {
  return PHASE_KINDS.includes(kind);
}

/** R3a: választható ablakok (ms) a fázisfajtákhoz; 0 = a teljes IR */
export const PHASE_WINDOWS_MS: readonly number[] = [0, 500, 100, 20, 5];
/** R3a: választható FDW-ciklusszámok; az alap 15 (a motoré is) */
export const FDW_CYCLES: readonly number[] = [3, 6, 15, 30, 60];
export const FDW_DEFAULT_CYCLES = 15;

/** R3a: a fázisfajták és az FDW kérésének paraméterei */
export interface AnalysisOptions {
  windowMs?: number;
  cycles?: number;
  /** Spektrogram és vízesés: a kért frekvenciasáv; nélküle a fajta alapkérése megy */
  band?: DecayBand;
  /** Spektrogram: a kért idő a hang megérkezésétől (ms); csak sávval együtt */
  rangeMs?: number;
}

/**
 * Egy elemzés azonosítója a tárolóban: `<pont>:<csatorna>:<fajta>` (utózengésnél `acoustics-octave|third`,
 * R3a fázisfajtáknál `<fajta>-w<ablak ms>`, FDW-nél `fdw-c<ciklus>`, sávra kért spektrogramnál és vízesésnél `<fajta>-b<alsó>-<felső>`, a
 * spektrogramnál a kért idővel: `…-t<ms>`).
 */
export function analysisKey(
  pointId: number,
  channel: MeasurementIrChannel,
  kind: AnalysisKind,
  bands: AnalysisBands = "octave",
  opts: AnalysisOptions = {}
): string {
  let part: string = kind;
  if (kind === "acoustics") part = `acoustics-${bands}`;
  else if (isPhaseKind(kind)) part = `${kind}-w${opts.windowMs ?? 0}`;
  else if (kind === "fdw") part = `fdw-c${opts.cycles ?? FDW_DEFAULT_CYCLES}`;
  else if ((kind === "spectrogram" || kind === "csd") && opts.band) part = `${kind}-b${opts.band.fMin}-${opts.band.fMax}${opts.rangeMs ? `-t${opts.rangeMs}` : ""}`;
  return `${pointId}:${channel}:${part}`;
}

/**
 * Leváltja-e a motorban az új (`next`) kérés a futót (`running`): ugyanannak a pontnak és csatornának a vízesése, másik
 * tartománnyal. A motor ilyenkor a régit abbahagyja (SUPERSEDED), ezért az új kérésnek nem kell megvárnia.
 */
export function replacesRunning(next: string, running: string): boolean {
  const csdOf = (key: string) => /^(\d+:\w+:csd)(?:-|$)/.exec(key)?.[1];
  return next !== running && csdOf(next) !== undefined && csdOf(next) === csdOf(running);
}

/** R3a: a fázis- és a csoportkésleltetés-nézet választható görbéi */
export type PhaseCurve = "measured" | "min" | "excess";
export const PHASE_CURVES: readonly PhaseCurve[] = ["measured", "min", "excess"];

/** Melyik `kind` adja a görbét: a mért a nézet saját fajtája, a minimál és a többlet a közös `min_phase` / `excess`. */
export function kindForCurve(view: "phase" | "group_delay", curve: PhaseCurve): AnalysisKind {
  if (curve === "min") return "min_phase";
  if (curve === "excess") return "excess";
  return view;
}

/** Fok −180..180 közé (a burkolt nézethez); nem véges érték → null. */
export function wrapDeg(v: number | null | undefined): number | null {
  if (typeof v !== "number" || !Number.isFinite(v)) return null;
  let d = v - 360 * Math.floor((v + 180) / 360);
  if (d >= 180) d -= 360;
  return d;
}

/**
 * Egy görbe értékei a nézethez az elemzés eredményéből: fázisnézetben fok (burkolt vagy kibontott), csoportkésleltetés-
 * nézetben ms. Ha az eredmény nem a görbéhez tartozik, null.
 */
export function curveValues(
  view: "phase" | "group_delay",
  curve: PhaseCurve,
  result: AnalysisResultMessage | null | undefined,
  unwrap: boolean
): Array<number | null> | null {
  if (!result || result.kind !== kindForCurve(view, curve)) return null;
  if (view === "group_delay") {
    return "gd_ms" in result ? result.gd_ms : null;
  }
  if (result.kind === "phase") return unwrap ? result.ph_unwrap : result.ph;
  if (result.kind === "min_phase" || result.kind === "excess") return unwrap ? result.ph : result.ph.map(wrapDeg);
  return null;
}

/**
 * Tengelytartomány a görbék értékeiből: a 2–98 %-os percentilisek (a nulláknál kiugró csoportkésleltetés ne nyomja
 * össze a képet), kis ráhagyással; üres adatnál a tartalék.
 */
export function robustRange(
  series: ReadonlyArray<ReadonlyArray<number | null>>,
  fallback: [number, number],
  minSpan = 1
): [number, number] {
  const vals: number[] = [];
  for (const s of series) for (const v of s) if (typeof v === "number" && Number.isFinite(v)) vals.push(v);
  if (vals.length === 0) return fallback;
  vals.sort((a, b) => a - b);
  const at = (q: number) => vals[Math.min(vals.length - 1, Math.max(0, Math.round(q * (vals.length - 1))))]!;
  let lo = at(0.02);
  let hi = at(0.98);
  if (hi - lo < minSpan) {
    const mid = (hi + lo) / 2;
    lo = mid - minSpan / 2;
    hi = mid + minSpan / 2;
  }
  const pad = (hi - lo) * 0.08;
  return [lo - pad, hi + pad];
}

export type AnalysisStatus = "pending" | "ok" | "error";

export interface RoomAnalysisEntry {
  /** A kérés azonosítója (`req`), amellyel a válasz párosul */
  req: string;
  status: AnalysisStatus;
  result: AnalysisResultMessage | null;
  /** Hibakód: a motoré (`IR_NOT_FOUND`, `BUSY` …) vagy a felületé (`TIMEOUT`, `NOT_SENT`) */
  error: string | null;
  /** F3: a megtartott eredmény érkezésének ideje (ms, `Date.now()`), a „frissítve hh:mm” sorhoz */
  at?: number;
}

/** A sáv középfrekvenciájának felirata: 1000 → „1k”, 63 → „63”, 31,5 → „31,5”. */
export function bandLabel(fc: number | null): string {
  if (fc === null) return "";
  if (fc >= 1000) {
    const k = fc / 1000;
    return `${Number.isInteger(k) ? k : k.toFixed(1)}k`;
  }
  return String(fc);
}

/** Lecsengési idő cellája: csak „ok” állapotban szám (másodperc, 2 tizedes), egyébként nincs érték. */
export function decayText(d: AnalysisDecay | undefined): string | null {
  if (!d || d.status !== "ok" || d.s === null || !Number.isFinite(d.s)) return null;
  return d.s.toFixed(2);
}

/** Nullable szám formázása; nem véges érték vagy null → null (a felület „–”-t ír). */
export function fixedOrNull(v: number | null | undefined, digits: number): string | null {
  return typeof v === "number" && Number.isFinite(v) ? v.toFixed(digits) : null;
}

/** Pontonkénti, csatornánkénti IR-csatornák a mérés csatornája szerint (mint az IR-panelnél). */
export function analysisChannels(channel: string | undefined): MeasurementIrChannel[] {
  if (channel === "left") return ["left"];
  if (channel === "right") return ["right"];
  return ["left", "right"];
}

/** A hang sebessége (m/s, kb. 20 °C-os levegőben) az ETC-csúcsok többletútjához. */
export const SPEED_OF_SOUND_M_S = 343;

/**
 * Egy ETC-csúcs többletútja (m) a fő csúcshoz, azaz rendesen a közvetlen hanghoz képest. Ez nem a fal távolsága: a
 * visszavert hang ennyivel hosszabb utat tett meg. null: a fő csúcs maga, a nála korábbi csúcsok, és ami 0,1 m-re
 * kerekítve nulla.
 */
export function extraPathMeters(tMs: number): number | null {
  if (!Number.isFinite(tMs)) return null;
  const m = Math.round(((tMs * SPEED_OF_SOUND_M_S) / 1000) * 10) / 10;
  return m > 0 ? m : null;
}

/** Egy ETC-csúcs felirata: idő, a fő csúcs utániaknál a többletút, és a szint. */
export function etcPeakText(p: { t_ms: number; db: number }): string {
  const m = extraPathMeters(p.t_ms);
  const time = `${(Math.round(p.t_ms * 10) / 10).toFixed(1)} ms`;
  return `${time}${m === null ? "" : ` (+${m.toFixed(1)} m)`} ${p.db.toFixed(1)} dB`;
}
