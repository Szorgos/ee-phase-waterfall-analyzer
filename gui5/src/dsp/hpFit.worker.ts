/**
 * Web Worker: a fejhallgató-korrekció (`computeHeadphoneCorrection`, 0,5–0,9 s) a fő szálon kívül fut, így a
 * felület nem akad meg. A Vite `?worker&inline` importja az `app.js`-be ágyazza (blob-URL), ezért a `gui5/dist`
 * továbbra is három fájl marad. Ha a Worker nem indul el, a futtató (`hpFitRunner.ts`) a fő szálon számol.
 */
import { computeHeadphoneCorrection, type HeadphoneCorrectionInput } from "@/dsp/peqFit";

interface WorkerScope {
  onmessage: ((ev: MessageEvent<{ id: number; input: HeadphoneCorrectionInput }>) => void) | null;
  postMessage: (msg: unknown) => void;
}

const scope = self as unknown as WorkerScope;

scope.onmessage = (ev) => {
  const { id, input } = ev.data;
  try {
    scope.postMessage({ id, ok: true, result: computeHeadphoneCorrection(input) });
  } catch (e) {
    scope.postMessage({ id, ok: false, error: e instanceof Error ? e.message : String(e) });
  }
};
