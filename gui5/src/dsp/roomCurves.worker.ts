/**
 * Web Worker: a szobarajz nyílásos görbéje (`computeRoomCurves`) a fő szálon kívül. Új nyílásnál vagy szobaméretnél
 * az egyenletrendszer elkészítése tizedmásodpercekig tart. A Vite `?worker&inline` importja az `app.js`-be ágyazza.
 * Ha a Worker nem indul el, a futtató (`roomCurvesRunner.ts`) a fő szálon számol.
 */
import { computeRoomCurves } from "@/dsp/roomOpening";
import type { RoomCurvesJob } from "@/dsp/roomCurvesRunner";

interface WorkerScope {
  onmessage: ((ev: MessageEvent<{ id: number; job: RoomCurvesJob }>) => void) | null;
  postMessage: (msg: unknown) => void;
}

const scope = self as unknown as WorkerScope;

scope.onmessage = (ev) => {
  const { id, job } = ev.data;
  scope.postMessage({ id, result: computeRoomCurves(job.layout, job.openings, job.t60, job.draft) });
};
