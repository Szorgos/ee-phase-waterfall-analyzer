/**
 * Web Worker: a szobarajz nyílásos görbéje és hullámtérképe a fő szálon kívül. A görbénél új nyíláskor vagy szobaméretkor
 * az egyenletrendszer elkészítése tizedmásodpercekig tart. A Vite `?worker&inline` importja az `app.js`-be ágyazza.
 * Ha a Worker nem indul el, a futtató (`roomCurvesRunner.ts`) a fő szálon számol.
 */
import { solveRoomJob, type RoomJob } from "@/dsp/roomJobs";

interface WorkerScope {
  onmessage: ((ev: MessageEvent<{ id: number; job: RoomJob }>) => void) | null;
  postMessage: (msg: unknown) => void;
}

const scope = self as unknown as WorkerScope;

scope.onmessage = (ev) => {
  const { id, job } = ev.data;
  scope.postMessage({ id, result: solveRoomJob(job) });
};
