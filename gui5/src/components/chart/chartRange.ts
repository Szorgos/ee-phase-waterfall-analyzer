// A mérési grafikonok állítható tartománya: a számmezők, a gyorsgombok és az egérgörgő ugyanazt az állapotot
// (`chartPrefs.zoom`) állítja. Tiszta, DOM-mentes függvények; a felület a `ChartRangeButton`.
//
// Az alap (nagyítatlan) tartománynál szélesebb is beállítható (pl. 10 Hz-től a 20 Hz-nél induló grafikonon). Ilyenkor
// a `fullX` / `fullY` őrzi a kiszélesített teljes tartományt, és a görgő ezen belül nagyít.

import { robustRange } from "@/dsp/roomAnalysis";
import { niceStep, type ChartSeries, type XAxisKind } from "@/components/chart/chartModel";
import { CHART_ZOOM_MAX, clampRangeToBounds, resolveChartZoom, type ChartZoomState } from "@/components/chart/chartZoom";

export type Range = [number, number];
/** Vízszintes, függőleges, illetve a külön időtengely (spektrogram, vízesés). */
export type RangeAxis = "x" | "y" | "t";

export const RANGE_BASS_HZ: Range = [10, 200];
export const RANGE_FULL_HZ: Range = [20, 20000];
/** A megadható szint határai (dB). */
const DB_LIMITS: Range = [-160, 60];

/** A grafikon tengelyei az alap (nagyítatlan) tartományukkal. */
export interface ChartAxes {
  kind: XAxisKind;
  /** `null` = még nincs adat. */
  domain: Range | null;
  yRange: Range;
  yUnit: string;
  /** Rögzített értelmű függőleges tengely (±180°-os fázis): nem állítható. */
  yFixed?: boolean;
  /** A frekvenciatartományt a fölötte álló grafikon adja (`domain`): itt nem állítható. */
  xFixed?: boolean;
  /** A megadható frekvencia határai, ha az alapnál több is kérhető. */
  xLimit?: Range;
  /**
   * Az alaptartomány a látható görbékkel együtt változik (Convolver): a beállított tartomány a teljes tartományát is
   * megőrzi, hogy egy új szűrő vagy mérés ne szorítsa össze.
   */
  autoBase?: boolean;
  /** Külön időtengely (ms), ha a grafikonnak van: az alaptartománya. */
  time?: Range;
  /** A megadható idő határai, ha az alapnál több is kérhető. */
  timeLimit?: Range;
}

export interface ChartView {
  /** A kirajzolandó tartományok. */
  x: Range | null;
  y: Range;
  t: Range | null;
  /** A teljes tartományok, amelyeken belül a görgő nagyít. */
  fullX: Range | null;
  fullY: Range;
  /** A nagyított rész; `null` = a teljes tartomány látszik. */
  zoomX: Range | null;
  zoomY: Range | null;
  /** Eltér-e a tengely az alaptartománytól. */
  xSet: boolean;
  ySet: boolean;
  /** Bármelyik tengely eltér az alaptartománytól. */
  zoomed: boolean;
  /**
   * A táblázat és a szövegexport tartománya, vagy `null`, ha minden adat kell. Csak a „Tartomány” ablakban beállított
   * tartomány vág; a puszta görgős nagyítás nézelődés, abból nem veszhet el adat (J3).
   */
  cut: Range | null;
}

const union = (a: Range, b: Range | undefined): Range => (b ? [Math.min(a[0], b[0]), Math.max(a[1], b[1])] : a);
const same = (a: Range, b: Range) => a[0] === b[0] && a[1] === b[1];

/** A látható tartományok a mentett állapotból. */
export function resolveChartView(axes: ChartAxes, saved: ChartZoomState | undefined): ChartView {
  const st = saved && {
    ...saved,
    ...(axes.yFixed ? { y: null, fullY: undefined } : {}),
    ...(axes.xFixed ? { x: null, fullX: undefined } : {}),
  };
  const fullX = axes.domain && union(axes.domain, st?.fullX);
  const fullY = union(axes.yRange, st?.fullY);
  const z = resolveChartZoom(fullX, fullY, st, axes.kind);
  const tLimit = axes.timeLimit ?? axes.time;
  // A határt pontosan kitöltő beállítás is beállítás (a `clampRangeToBounds` erre `null`-t ad)
  const t = axes.time && tLimit ? (clampRangeToBounds(tLimit, st?.t, false) ?? (st?.t && st.t[0] <= tLimit[0] && st.t[1] >= tLimit[1] ? tLimit : axes.time)) : null;
  const xSet = z.x !== null || (axes.domain !== null && !same(fullX!, axes.domain));
  const ySet = z.y !== null || !same(fullY, axes.yRange);
  return {
    cut: xSet && saved?.keep ? (z.x ?? fullX) : null,
    x: z.x ?? fullX,
    y: z.y ?? fullY,
    t,
    fullX,
    fullY,
    zoomX: z.x,
    zoomY: z.y,
    xSet,
    ySet,
    zoomed: xSet || ySet || (t !== null && !same(t, axes.time!)),
  };
}

/** A tengely megadható határai; `null` = a tengely nem állítható. */
export function axisLimits(axes: ChartAxes, axis: RangeAxis): Range | null {
  if (axis === "t") return axes.timeLimit ?? axes.time ?? null;
  if (axis === "x") {
    if (!axes.domain || axes.xFixed) return null;
    if (axes.xLimit) return union(axes.domain, axes.xLimit);
    // A csak mély hangokra számolt grafikonon (pl. szobarajz) a sávon kívül nincs mit mutatni
    return axes.kind === "logFreq" && isWideBand(axes.domain)
      ? union(axes.domain, [RANGE_BASS_HZ[0], RANGE_FULL_HZ[1]])
      : axes.domain;
  }
  if (axes.yFixed) return null;
  if (axes.yUnit === "dB") return union(axes.yRange, DB_LIMITS);
  const m = Math.ceil(10 * Math.max(Math.abs(axes.yRange[0]), Math.abs(axes.yRange[1]), 0.1));
  // Ami sosem negatív (lecsengés, 0–1 közti mutató), annak a tengelye sem mehet nulla alá
  return [axes.yRange[0] >= 0 ? 0 : -m, m];
}

/** A teljes hangtartományt mutató grafikon-e: csak itt van értelme a „Mély” és a „Teljes” gombnak. */
export const isWideBand = (domain: Range) => domain[1] > 1000;

export type RangeErrorCode = "number" | "outside" | "order" | "narrow";
export interface RangeError {
  field: "lo" | "hi";
  code: RangeErrorCode;
}

/** A beírt tartomány ellenőrzése; `edited` az utoljára szerkesztett mező (a sorrendhiba ott jelenik meg). */
export function checkRange(
  axes: ChartAxes,
  axis: RangeAxis,
  lo: number,
  hi: number,
  edited: "lo" | "hi" = "hi"
): RangeError | null {
  const limits = axisLimits(axes, axis);
  if (!limits) return { field: edited, code: "outside" };
  for (const [field, v] of [["lo", lo], ["hi", hi]] as const) {
    if (!Number.isFinite(v)) return { field, code: "number" };
    if (v < limits[0] || v > limits[1]) return { field, code: "outside" };
  }
  if (lo >= hi) return { field: edited, code: "order" };
  const base = axis === "x" ? axes.domain! : axis === "y" ? axes.yRange : axes.time!;
  const full = union(base, [lo, hi]);
  const u = (v: number) => (axis === "x" && axes.kind === "logFreq" ? Math.log10(v) : v);
  if ((u(hi) - u(lo)) * CHART_ZOOM_MAX * (1 + 1e-9) < u(full[1]) - u(full[0])) return { field: edited, code: "narrow" };
  return null;
}

/** Egy tengely beállítása (ellenőrzött értékkel); a többi tengely állapota marad. */
export function withAxisRange(
  axes: ChartAxes,
  saved: ChartZoomState | undefined,
  axis: RangeAxis,
  range: Range
): ChartZoomState {
  const next: ChartZoomState = { x: null, y: null, ...saved, keep: true };
  if (axis === "t") return { ...next, t: range };
  const base = axis === "x" ? axes.domain! : axes.yRange;
  const full = union(base, range);
  const wide = same(full, base) && !axes.autoBase ? undefined : full;
  return axis === "x" ? { ...next, x: range, fullX: wide } : { ...next, y: range, fullY: wide };
}

/** „Igazítás a méréshez”: a látható görbék teljes szélessége és magassága, a megadható határokon belül. */
export function fitRanges(axes: ChartAxes, series: ReadonlyArray<ChartSeries>): Partial<Record<"x" | "y", Range>> {
  const out: Partial<Record<"x" | "y", Range>> = {};
  // A sáv alakú görbe értéke szélesség (±), nem hely a tengelyen
  const curves = series.filter((s) => !s.band);
  const limX = axisLimits(axes, "x");
  if (!limX) return out;
  let lo = Infinity;
  let hi = -Infinity;
  const ys = curves.map((s) =>
    s.y.filter((v, i) => {
      const x = s.x[i];
      if (typeof v !== "number" || !Number.isFinite(v) || x === undefined || x < limX[0] || x > limX[1]) return false;
      lo = Math.min(lo, x);
      hi = Math.max(hi, x);
      return true;
    })
  ) as number[][];
  if (!(hi > lo)) return out;
  out.x = [lo, hi];
  const limY = axisLimits(axes, "y");
  if (!limY) return out;
  let y: Range;
  if (axes.yUnit === "dB") {
    let a = Infinity;
    let b = -Infinity;
    for (const v of ys.flat()) {
      a = Math.min(a, v);
      b = Math.max(b, v);
    }
    a = Math.floor((a - 1) / 5) * 5;
    b = Math.ceil((b + 1) / 5) * 5;
    y = [a, Math.max(b, a + 10)];
  } else y = robustRange(ys, axes.yRange, (axes.yRange[1] - axes.yRange[0]) / 20);
  y = [Math.max(limY[0], y[0]), Math.min(limY[1], y[1])];
  if (y[1] > y[0]) out.y = y;
  return out;
}

/** A számmezők léptetése: frekvencián 1, 10 vagy 100 Hz az érték szerint; máshol a tartomány kb. ötvenede. */
export function rangeStep(axis: RangeAxis, kind: XAxisKind, value: number, range: Range): number {
  if (axis === "x" && kind === "logFreq") return value < 100 ? 1 : value < 1000 ? 10 : 100;
  return niceStep(range[1] - range[0], 50);
}

/** A görbék pontjai csak a látható tartományból (táblázat, szövegexport). */
export function clipSeries(series: ReadonlyArray<ChartSeries>, range: Range): ChartSeries[] {
  const inside = (x: number) => x >= range[0] - 1e-9 && x <= range[1] + 1e-9;
  return series.map((s) => ({
    ...s,
    x: s.x.filter(inside),
    y: s.y.filter((_, i) => i < s.x.length && inside(s.x[i]!)),
    ...(s.band ? { band: { center: s.band.center.filter((_, i) => i < s.x.length && inside(s.x[i]!)) } } : {}),
  }));
}
