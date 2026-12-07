/**
 * A fejhallgató-korrekció futtatója: Web Workerben, ha az elindul, különben a fő szálon.
 *
 * Miért kell tartalék: a `gui5/dist` Linuxon és macOS-en `file://` alól töltődik be. A Worker az `app.js`-be ágyazott
 * blob-URL-ből indul (nincs külön fájl), de a blob-Worker támogatása a WebView-motoroktól függ. Ha a Worker nem jön
 * létre, hibát jelez, vagy `WORKER_TIMEOUT_MS` alatt nem válaszol, a futtató véglegesen a fő szálra vált, és ott
 * számolja újra a függő feladatokat. Az eredmény mindkét úton ugyanaz a `computeHeadphoneCorrection` kimenete.
 */
import {
  computeHeadphoneCorrection,
  type HeadphoneCorrectionInput,
  type HeadphoneCorrectionResult,
} from "@/dsp/peqFit";
import HpFitWorker from "@/dsp/hpFit.worker.ts?worker&inline";

export type HpFitVia = "worker" | "main";

export type HpFitOutcome =
  | { ok: true; result: HeadphoneCorrectionResult; via: HpFitVia }
  | { ok: false; error: string; via: HpFitVia };

/** Ha a Worker eddig nem válaszol, a fő szálon számolunk (egy számítás a Workerben 0,5–0,9 s). */
export const WORKER_TIMEOUT_MS = 15000;

interface PendingJob {
  input: HeadphoneCorrectionInput;
  resolve: (o: HpFitOutcome) => void;
  timer: ReturnType<typeof setTimeout>;
}

function computeOnMain(input: HeadphoneCorrectionInput): Promise<HpFitOutcome> {
  // Egy makrofeladattal később, hogy a „Számolás…” felirat előbb megjelenhessen.
  return new Promise((resolve) => {
    setTimeout(() => {
      try {
        resolve({ ok: true, result: computeHeadphoneCorrection(input), via: "main" });
      } catch (e) {
        resolve({ ok: false, error: e instanceof Error ? e.message : String(e), via: "main" });
      }
    }, 0);
  });
}

export class HpFitRunner {
  private worker: Worker | null = null;
  private workerFailed = false;
  private seq = 0;
  private pending = new Map<number, PendingJob>();

  /** Melyik úton fut a következő számítás (a felület és a tesztek ezt kiírhatják). */
  get mode(): HpFitVia {
    return this.workerFailed ? "main" : "worker";
  }

  private ensureWorker(): Worker | null {
    if (this.workerFailed) return null;
    if (this.worker) return this.worker;
    try {
      if (typeof Worker === "undefined") throw new Error("no Worker");
      const w = new HpFitWorker();
      w.onmessage = (ev: MessageEvent<{ id: number; ok: boolean; result?: HeadphoneCorrectionResult; error?: string }>) => {
        const d = ev.data;
        const job = this.pending.get(d.id);
        if (!job) return;
        clearTimeout(job.timer);
        this.pending.delete(d.id);
        job.resolve(
          d.ok && d.result
            ? { ok: true, result: d.result, via: "worker" }
            : { ok: false, error: d.error ?? "worker", via: "worker" }
        );
      };
      w.onerror = () => this.failWorker();
      w.onmessageerror = () => this.failWorker();
      this.worker = w;
      return w;
    } catch {
      this.workerFailed = true;
      return null;
    }
  }

  /** A Worker végleges kikapcsolása; a függő feladatok a fő szálon futnak le. */
  private failWorker(): void {
    this.workerFailed = true;
    try {
      this.worker?.terminate();
    } catch {
      // Figyelmen kívül hagyható
    }
    this.worker = null;
    const jobs = [...this.pending.values()];
    this.pending.clear();
    for (const job of jobs) {
      clearTimeout(job.timer);
      void computeOnMain(job.input).then(job.resolve);
    }
  }

  run(input: HeadphoneCorrectionInput): Promise<HpFitOutcome> {
    const w = this.ensureWorker();
    if (!w) return computeOnMain(input);
    return new Promise((resolve) => {
      const id = ++this.seq;
      const timer = setTimeout(() => this.failWorker(), WORKER_TIMEOUT_MS);
      this.pending.set(id, { input, resolve, timer });
      try {
        w.postMessage({ id, input });
      } catch {
        this.failWorker();
      }
    });
  }

  dispose(): void {
    for (const job of this.pending.values()) clearTimeout(job.timer);
    this.pending.clear();
    try {
      this.worker?.terminate();
    } catch {
      // Figyelmen kívül hagyható
    }
    this.worker = null;
  }
}

let shared: HpFitRunner | null = null;

/** Közös futtató (egy Worker az alkalmazásban). */
export function getHpFitRunner(): HpFitRunner {
  if (!shared) shared = new HpFitRunner();
  return shared;
}
