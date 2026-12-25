/**
 * A Convolver színpadának nézete: automatikus igazítás a látható görbékhez (szűrő, célsáv, mért, várható), és kézi
 * nagyítás, eltolás. Az állapot a mérési grafikonokéval közös (`chartPrefs.zoom`), így a „Tartomány” ablak, az egér és a
 * gombok ugyanazt állítják; ha nincs mentett nézet, a tengelyek a görbéket követik. Tiszta, DOM-mentes függvények.
 */
import { resolveChartView, type ChartAxes, type ChartView, type Range } from "@/components/chart/chartRange";
import { panXRange, panYRange, zoomXRange, zoomYRange, type ChartZoomState } from "@/components/chart/chartZoom";
import type { EqTargetOverlayResult } from "@/dsp/eqTargetOverlay";
import { makeFreqAxis, type FreqRangeId } from "@/dsp/freqAxis";

export const CONV_CHART_ID = "conv-stage";

/** Meddig nagyítható ki és tolható el a nézet (Hz, dB). */
export const CONV_LIMIT_X: Range = [1, 24000];
const CONV_LIMIT_Y: Range = [-80, 40];
/** Az automatikus skála legfeljebb ennyivel megy a legmagasabb pont alá: egy mély levágás ne lapítsa össze a többit. */
const AUTO_MAX_SPAN_DB = 45;
/** Ez alatt a görbék a skála alját nem nyújtják (a hallható sáv alatti levágás). */
const AUTO_FLOOR_FROM_HZ = 20;
const FILTER_STEPS = 600;

interface Curve {
  freq: ArrayLike<number>;
  db: ArrayLike<number>;
}

export interface ConvCurvesInput {
  /** A betöltött szűrő nagyságmenete a megadott frekvenciákon, vagy `null`. */
  filter: ((freqs: number[]) => { db: ArrayLike<number> } | null) | null;
  overlay: EqTargetOverlayResult;
  /** Az Equalizer választott frekvenciatartománya: mérés nélkül ez az alap. */
  freqRange: FreqRangeId;
  nyquist: number;
}

/** Az alap frekvenciatartomány: mérésnél a mért sáv, különben az Equalizer tartománya. */
export function convAutoX({ overlay, freqRange }: Pick<ConvCurvesInput, "overlay" | "freqRange">): Range {
  const f = overlay.mode === "expected" ? overlay.expected?.freq : undefined;
  if (f && f.length > 1) {
    const x: Range = [Math.max(CONV_LIMIT_X[0], f[0]!), Math.min(CONV_LIMIT_X[1], f[f.length - 1]!)];
    if (x[1] > x[0]) return x;
  }
  const axis = makeFreqAxis(freqRange);
  return [Math.max(CONV_LIMIT_X[0], axis.fMin), axis.fMax];
}

/** A megadott sávban látható görbék (a Nyquist fölött a grafikon sem rajzol). */
function visibleCurves(input: ConvCurvesInput, x: Range): Curve[] {
  const out: Curve[] = [];
  const top = Math.min(x[1], input.nyquist);
  if (input.filter && top > x[0]) {
    const ratio = top / x[0];
    const freq = Array.from({ length: FILTER_STEPS + 1 }, (_, i) => x[0] * Math.pow(ratio, i / FILTER_STEPS));
    const curve = input.filter(freq);
    if (curve) out.push({ freq, db: curve.db });
  }
  if (input.overlay.mode !== "none") {
    for (const b of input.overlay.bands) out.push({ freq: b.freq, db: b.lo }, { freq: b.freq, db: b.hi });
    const e = input.overlay.expected;
    if (input.overlay.mode === "expected" && e) {
      out.push({ freq: e.freq, db: e.measuredNormDb }, { freq: e.freq, db: e.expectedDb });
    }
  }
  return out;
}

/** A görbék legkisebb és legnagyobb értéke a látható sávban; a sáv alatti levágás az aljába nem számít bele. */
function extent(curves: Curve[], x: Range, nyquist: number, floorFrom: number): Range | null {
  let lo = Infinity;
  let hi = -Infinity;
  for (const c of curves) {
    for (let i = 0; i < c.freq.length; i++) {
      const f = c.freq[i]!;
      const v = c.db[i]!;
      if (f < x[0] * (1 - 1e-9) || f > Math.min(x[1] * (1 + 1e-9), nyquist) || !Number.isFinite(v)) continue;
      if (v > hi) hi = v;
      if (f >= floorFrom && v < lo) lo = v;
    }
  }
  if (!Number.isFinite(hi)) return null;
  return [Number.isFinite(lo) ? lo : hi, hi];
}

/**
 * Az automatikus függőleges tartomány: minden látható görbe teteje belefér, a 0 dB vonal mindig látszik, a határok
 * 5 dB-re kerekítve.
 */
export function convAutoY(input: ConvCurvesInput, x: Range): Range {
  const floorFrom = x[1] > AUTO_FLOOR_FROM_HZ ? AUTO_FLOOR_FROM_HZ : 0;
  const ext = extent(visibleCurves(input, x), x, input.nyquist, floorFrom);
  if (!ext) return [-15, 15];
  const hi = Math.ceil((Math.max(ext[1], 0) + 1) / 5) * 5;
  const lo = Math.floor((Math.min(ext[0], 0) - 1) / 5) * 5;
  return [Math.max(lo, hi - AUTO_MAX_SPAN_DB), hi];
}

/** Kézi nézetnél: kilóg-e valamelyik görbe teteje, vagy a képen kívülre esik-e a sáv nagy része (az „Igazítás” jelzése). */
export function convOutOfView(input: ConvCurvesInput, view: ChartView): boolean {
  if (!view.x || !view.ySet) return false;
  const auto = convAutoY(input, view.x);
  const ext = extent(visibleCurves(input, view.x), view.x, input.nyquist, 0);
  return ext !== null && (ext[1] > view.y[1] || auto[0] >= view.y[1] || ext[1] < view.y[0]);
}

export function convAxes(domain: Range, yRange: Range): ChartAxes {
  return { kind: "logFreq", domain, yRange, yUnit: "dB", xLimit: CONV_LIMIT_X, autoBase: true };
}

export interface ConvStageView {
  axes: ChartAxes;
  view: ChartView;
  /** Kézi nézetnél kilóg a képből valamelyik görbe. */
  outOfView: boolean;
}

/** A színpad tengelyei és látható tartománya: mentett nézet nélkül a görbékhez igazítva. */
export function convStageView(input: ConvCurvesInput, saved: ChartZoomState | undefined): ConvStageView {
  const domain = convAutoX(input);
  const x = resolveChartView(convAxes(domain, [-15, 15]), saved).x ?? domain;
  const axes = convAxes(domain, convAutoY(input, x));
  const view = resolveChartView(axes, saved);
  return { axes, view, outOfView: convOutOfView(input, view) };
}

const union = (a: Range, b: Range): Range => [Math.min(a[0], b[0]), Math.max(a[1], b[1])];
const put = (saved: ChartZoomState | undefined, axis: "x" | "y", full: Range, next: Range | null): ChartZoomState => ({
  ...(saved ?? { x: null, y: null }),
  ...(axis === "x" ? { x: next ?? full, fullX: full } : { y: next ?? full, fullY: full }),
});

/** Nagyítás (`factor > 1`) vagy kicsinyítés egy tengelyen; `frac`: a helyben maradó pont (0 = bal / alsó szél). */
export function convZoom(
  saved: ChartZoomState | undefined,
  view: ChartView,
  axis: "x" | "y",
  frac: number,
  factor: number
): ChartZoomState {
  if (axis === "x") {
    const full = union(view.fullX ?? CONV_LIMIT_X, CONV_LIMIT_X);
    return put(saved, "x", full, zoomXRange(full, view.x, frac, factor, "logFreq"));
  }
  const full = union(view.fullY, CONV_LIMIT_Y);
  return put(saved, "y", full, zoomYRange(full, view.y, frac, factor));
}

/** Eltolás a látható sáv arányában (jobbra, illetve felfelé pozitív). `from`: a húzás kezdetén látható tartomány. */
export function convPan(
  saved: ChartZoomState | undefined,
  view: ChartView,
  axis: "x" | "y",
  delta: number,
  from?: Range
): ChartZoomState {
  if (axis === "x") {
    const full = union(view.fullX ?? CONV_LIMIT_X, CONV_LIMIT_X);
    return put(saved, "x", full, panXRange(full, from ?? view.x, delta, "logFreq"));
  }
  const full = union(view.fullY, CONV_LIMIT_Y);
  return put(saved, "y", full, panYRange(full, from ?? view.y, delta));
}