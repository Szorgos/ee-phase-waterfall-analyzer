import type { AnalysisBands, AnalysisDecay, AnalysisKind, AnalysisResultMessage, MeasurementIrChannel } from "@/ws/protocol";

/** A motor képessége (`state.caps`), amely nélkül az `analysis_request` nem küldhető. */
export const ROOM_ANALYSIS_CAP = "room_analysis";

/** Egy elemzés azonosítója a tárolóban: `<pont>:<csatorna>:<fajta>` (utózengésnél `acoustics-octave|third`). */
export function analysisKey(
  pointId: number,
  channel: MeasurementIrChannel,
  kind: AnalysisKind,
  bands: AnalysisBands = "octave"
): string {
  return `${pointId}:${channel}:${kind === "acoustics" ? `acoustics-${bands}` : kind}`;
}

export type AnalysisStatus = "pending" | "ok" | "error";

export interface RoomAnalysisEntry {
  /** A kérés azonosítója (`req`), amellyel a válasz párosul */
  req: string;
  status: AnalysisStatus;
  result: AnalysisResultMessage | null;
  /** Hibakód: a motoré (`IR_NOT_FOUND`, `BUSY` …) vagy a felületé (`TIMEOUT`, `NOT_SENT`) */
  error: string | null;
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
