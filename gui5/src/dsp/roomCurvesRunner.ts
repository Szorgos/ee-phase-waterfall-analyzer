/**
 * A szobarajz nyílásos görbéjének, illetve hullámtérképének futtatója (mindkettőhöz saját példány): Web Workerben, ha az elindul, különben a fő szálon (ugyanaz a minta, mint a
 * `hpFitRunner.ts`-ben, ugyanazon okból). Egyszerre egy számítás fut, és csak a legutóbbi kérés várakozik: húzás közben
 * a közbenső helyzetek kimaradnak, így a görbe nem marad le.
 */
import { solveRoomJob, type RoomCurvesJob, type RoomJob, type RoomJobResult } from "@/dsp/roomJobs";
import RoomCurvesWorker from "@/dsp/roomCurves.worker.ts?worker&inline";

type Done<J extends RoomJob> = (result: RoomJobResult<J>) => void;

/** A legnagyobb engedett nyílás a mért gépen kb. 3 s; ennél jóval tovább csak egy be nem induló Worker tart. */
export const ROOM_WORKER_TIMEOUT_MS = 30000;

export class RoomCurvesRunner<J extends RoomJob = RoomCurvesJob> {
  private worker: Worker | null = null;
  private workerFailed = false;
  private seq = 0;
  private running: { id: number; job: J; done: Done<J>; timer: ReturnType<typeof setTimeout> } | null = null;
  private waiting: { job: J; done: Done<J> } | null = null;

  private ensureWorker(): Worker | null {
    if (this.workerFailed) return null;
    if (this.worker) return this.worker;
    try {
      if (typeof Worker === "undefined") throw new Error("no Worker");
      const w = new RoomCurvesWorker();
      w.onmessage = (ev: MessageEvent<{ id: number; result: RoomJobResult<J> }>) => this.finish(ev.data.id, ev.data.result);
      w.onerror = () => this.failWorker();
      w.onmessageerror = () => this.failWorker();
      this.worker = w;
      return w;
    } catch {
      this.workerFailed = true;
      return null;
    }
  }

  private failWorker(): void {
    this.workerFailed = true;
    this.worker?.terminate();
    this.worker = null;
    const r = this.running;
    if (!r) return;
    clearTimeout(r.timer);
    this.onMain(r.id, r.job);
  }

  private onMain(id: number, job: J): void {
    // Egy makrofeladattal később, hogy a felület előbb kirajzolhassa a mozgatott jelet.
    setTimeout(() => this.finish(id, solveRoomJob(job)), 0);
  }

  private finish(id: number, result: RoomJobResult<J>): void {
    const r = this.running;
    if (!r || r.id !== id) return;
    clearTimeout(r.timer);
    this.running = null;
    r.done(result);
    const next = this.waiting;
    this.waiting = null;
    if (next) this.run(next.job, next.done);
  }

  /** A `done` csak akkor hívódik meg, ha a kérést nem előzte meg újabb, még a sorra kerülése előtt. */
  run(job: J, done: Done<J>): void {
    if (this.running) {
      this.waiting = { job, done };
      return;
    }
    const id = ++this.seq;
    const w = this.ensureWorker();
    const timer = setTimeout(() => this.failWorker(), ROOM_WORKER_TIMEOUT_MS);
    this.running = { id, job, done, timer };
    if (!w) {
      clearTimeout(timer);
      this.onMain(id, job);
      return;
    }
    try {
      w.postMessage({ id, job });
    } catch {
      this.failWorker();
    }
  }

  /** A várakozó kérés elejtése és a Worker leállítása; a következő kérés újat indít. */
  dispose(): void {
    if (this.running) clearTimeout(this.running.timer);
    this.running = null;
    this.waiting = null;
    this.worker?.terminate();
    this.worker = null;
  }
}
