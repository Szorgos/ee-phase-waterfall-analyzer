// A Spektrogram látható tartománya (frekvencia, idő, szint) és az ebből következő kérés. Az állapot a közös
// `chartPrefs.zoom`, ugyanaz, amit a „Tartomány” ablak és a két gyorsgomb állít.

import { RANGE_FULL_HZ, type ChartAxes, type ChartView, type Range } from "@/components/chart/chartRange";
import { HEAT_RANGE_DB } from "@/components/chart/heatParts";
import { SPECTROGRAM_RANGE_MS, type DecayBand } from "@/dsp/noiseRing";

export const SPECTROGRAM_CHART_ID = "room-spectrum-time";

const AXES: ChartAxes = {
  kind: "logFreq",
  domain: RANGE_FULL_HZ,
  yRange: [-HEAT_RANGE_DB, 0],
  yUnit: "dB",
  time: [0, SPECTROGRAM_RANGE_MS],
};

/** A tengelyek; `xRange`: a frekvenciatartományt a fölötte álló grafikon adja, ilyenkor itt nem állítható. */
export function spectrogramAxes(xRange?: Range): ChartAxes {
  return xRange ? { ...AXES, domain: xRange, xFixed: true } : AXES;
}

/** A kép látható része. */
export interface SpectrogramWindow {
  /** Frekvencia (Hz). */
  x: Range;
  /** Idő a hang megérkezésétől (ms); 0-tól a hang előtti rész is látszik. */
  t: Range;
  /** Szint (dB): a színskála két vége. */
  y: Range;
}

export function windowOfView(view: ChartView): SpectrogramWindow {
  return { x: view.x ?? RANGE_FULL_HZ, t: view.t ?? AXES.time!, y: view.y };
}

/**
 * A motortól kért rész. A frekvencia három értékes jegyre, kifelé kerekítve: egy húzás ne adjon képpontonként új kérést. Az idő a
 * hang megérkezésétől a tartomány végéig tart, de legalább 50 ms.
 */
export function rangeAsk(w: { x: Range; t: Range }): { band: DecayBand; rangeMs: number } {
  const round = (v: number, up: boolean) => {
    const step = 10 ** (Math.floor(Math.log10(v)) - 2);
    const q = Number((v / step).toFixed(6)); // a lebegőpontos maradék nélkül (0,1 lépésnél)
    return Math.max(10, Math.min(20000, Number(((up ? Math.ceil(q) : Math.floor(q)) * step).toFixed(3))));
  };
  return { band: { fMin: round(w.x[0], false), fMax: round(w.x[1], true) }, rangeMs: Math.max(50, Math.ceil(w.t[1])) };
}
