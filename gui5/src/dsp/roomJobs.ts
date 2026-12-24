/** A szobarajz háttérben futó számításai: a nyílásos görbe és a hullámtérkép. A Worker és a fő szál ugyanezt hívja. */
import { computeRoomField, type RoomField, type RoomFieldInput } from "@/dsp/roomField";
import type { RoomLayout } from "@/dsp/roomModes";
import { computeRoomCurves, type RoomCurvesResult, type RoomOpening } from "@/dsp/roomOpening";

export interface RoomCurvesJob {
  layout: RoomLayout;
  openings: readonly RoomOpening[];
  t60: number;
  draft: boolean;
}

export interface RoomFieldJob {
  field: RoomFieldInput;
}

export type RoomJob = RoomCurvesJob | RoomFieldJob;
export type RoomJobResult<J extends RoomJob> = J extends RoomFieldJob ? RoomField | null : RoomCurvesResult;

export function solveRoomJob<J extends RoomJob>(job: J): RoomJobResult<J> {
  const j: RoomJob = job;
  const result = "field" in j ? computeRoomField(j.field) : computeRoomCurves(j.layout, j.openings, j.t60, j.draft);
  return result as RoomJobResult<J>;
}
