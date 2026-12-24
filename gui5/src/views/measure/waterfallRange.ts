// A mért vízesés látható tartománya (frekvencia, idő, szint). Az állapot a közös `chartPrefs.zoom`, amit a „Tartomány” ablak állít.

import { RANGE_FULL_HZ, type ChartAxes, type ChartView, type Range } from "@/components/chart/chartRange";
import { WATERFALL_LEVEL, WATERFALL_TIME_MAX_MS, WATERFALL_TIME_MS } from "@/dsp/waterfall3d";

export const WATERFALL_CHART_ID = "room-csd-canvas";

const AXES: ChartAxes = {
  kind: "logFreq",
  domain: RANGE_FULL_HZ,
  yRange: [WATERFALL_LEVEL[0], WATERFALL_LEVEL[1]],
  yUnit: "dB",
  time: [0, WATERFALL_TIME_MS],
  timeLimit: [0, WATERFALL_TIME_MAX_MS],
};

/** A tengelyek; `xRange`: a frekvenciatartományt a fölötte álló grafikon adja, ilyenkor itt nem állítható. */
export function waterfallAxes(xRange?: Range): ChartAxes {
  return xRange ? { ...AXES, domain: xRange, xFixed: true } : AXES;
}

/** A kép látható része; a szint alja a küszöb, ami alatt nincs rajz. */
export function waterfallWindow(view: ChartView): { x: Range; y: Range; t: Range } {
  return { x: view.x ?? RANGE_FULL_HZ, y: view.y, t: view.t ?? AXES.time! };
}
