import { useEffect, useId, useMemo, useRef, useState, type KeyboardEvent, type MouseEvent as ReactMouseEvent, type PointerEvent, type ReactNode } from "react";
import { AlertTriangle, Loader2, RotateCcw } from "lucide-react";
import { translate } from "@/i18n";
import { triggerTextDownload } from "@/dsp/presets";
import { formatNote } from "@/dsp/musicNote";
import { paintChart } from "@/components/chart/bandStrip";
import { ChartImageDialog, type ChartImageSource } from "@/components/chart/ChartImageDialog";
import { ChartRangeButton, useChartView } from "@/components/chart/ChartRangeButton";
import { clipSeries, type ChartAxes } from "@/components/chart/chartRange";
import { CursorSettings } from "@/components/chart/CursorSettings";
import { PHONE_QUERY, useMediaQuery } from "@/utils/useMediaQuery";
import { useAppStore } from "@/store/appStore";
import { paintCss, resolvePaint, SERIES_CAP, SERIES_COUNT, SERIES_DASH, SERIES_TOKENS, SERIES_WIDTH } from "@/theme/chartSeries";
import { ChartLegend, SeriesSwatch, type LegendItem } from "@/components/chart/ChartLegend";
import { isSeriesHidden, resolveNotation, useChartPrefs } from "@/components/chart/chartPrefs";
import {
  CHART_PAN_STEP,
  CHART_ZOOM_FACTOR,
  freqTicksForView,
  panXRange,
  panYRange,
  resetChartZoom,
  zoomXRange,
  zoomYRange,
  type ChartZoomState,
} from "@/components/chart/chartZoom";
import {
  buildExportText,
  buildTable,
  defaultCursor,
  formatValue,
  formatX,
  freqMinorTicks,
  freqTickLabel,
  freqTicks,
  minorBetween,
  niceTicks,
  stepCursor,
  tickLabel,
  valueAt,
  xDomain,
  yGrid,
  type ChartSeries,
  type XAxisSpec,
  type YAxisSpec,
} from "@/components/chart/chartModel";

/** A mellékvonalak átlátszósága a fővonalakhoz képest (B2). */
const MINOR_ALPHA = 0.45;
/** B3: ennél kisebb egérmozgás (képpont) kattintás (rögzítés), nagyobb húzás (eltolás). */
export const DRAG_THRESHOLD_PX = 4;
/** B2: az értékbuborékban legfeljebb ennyi görbe sora látszik, a többi „+N”. */
export const BUBBLE_MAX_ROWS = 4;
/** B2: a buborék becsült szélessége; ha a kurzor jobb oldalán nem fér el, a bal oldalra ugrik. */
const BUBBLE_EST_W = 120;
const BUBBLE_GAP = 10;

/** Görgős nagyítási mód: „plain” = sima görgő is nagyít (nem görgethető színpad), „ctrl” = csak Ctrl+görgő. */
export type ChartWheelZoom = "plain" | "ctrl";

/** A témából (CSS-tokenek) olvasott rajzszínek; témaváltáskor újraolvasva. Beégetett szín nincs (R20). */
export interface ChartColors {
  bg: string;
  grid: string;
  text: string;
  strong: string;
  mark: string;
  series: string[];
  /** Az adatszín-tokenek (`SERIES_TOKENS`) kiolvasott értéke, a `paint` feloldásához. */
  tokens: Record<string, string>;
  /** B2b: a rétegek felületi tokenjei (`UI_TOKENS`: kiemelőszín, figyelmeztetés, halvány szöveg). */
  ui?: Record<string, string>;
}

/** B2b: a rajzolt rétegek (javítható sáv, sávcsík, küszöb) felületi tokenjei; beégetett szín nincs (R20). */
export const UI_TOKENS = ["--accent", "--accent-soft", "--accent-text", "--warn", "--warn-text", "--ink-muted", "--danger", "--ok"] as const;

/**
 * A rajzfelület a keret szegélyén BELÜLI terület: a vásznak `absolute inset-0`-val ezt töltik ki. A
 * `getBoundingClientRect()` a szegélyt is tartalmazza (2 × 1 px), ezért abból méretezve a kép 2 px-szel összenyomódna,
 * és a mutató 1 px-szel elcsúszna. Bal felső sarok (kliens-koordinátában) és méret CSS-pixelben.
 */
export function chartInnerBox(wrap: HTMLElement): { left: number; top: number; width: number; height: number } {
  const rect = wrap.getBoundingClientRect();
  // Elrendezés nélküli környezet (jsdom): a kliensméret mindig 0, csak a külső méret létezik. Valódi böngészőben a
  // látható keretnek van kliensmérete; a rejtett keretnél mindkettő 0, és a rajz amúgy is kimarad (R5).
  if (wrap.clientWidth === 0 && wrap.clientHeight === 0) {
    return { left: rect.left, top: rect.top, width: rect.width, height: rect.height };
  }
  return {
    left: rect.left + wrap.clientLeft,
    top: rect.top + wrap.clientTop,
    width: wrap.clientWidth,
    height: wrap.clientHeight,
  };
}

export function readColors(): ChartColors {
  const s = getComputedStyle(document.documentElement);
  const v = (name: string, fb: string) => s.getPropertyValue(name).trim() || fb;
  const text = v("--ink-subtle", "gray");
  return {
    bg: v("--surface-0", "transparent"),
    grid: v("--border", text),
    text,
    strong: v("--ink", text),
    mark: v("--warn-text", text),
    series: Array.from({ length: SERIES_COUNT }, (_, i) => v(`--series-${i + 1}`, text)),
    tokens: Object.fromEntries(SERIES_TOKENS.map((tok) => [tok, v(tok, text)])),
    ui: Object.fromEntries(UI_TOKENS.map((tok) => [tok, v(tok, text)])),
  };
}

/** A felületi token értéke a rajzhoz (ha a téma nem adja meg: a halvány szöveg színe). */
export function uiColor(c: ChartColors, token: (typeof UI_TOKENS)[number]): string {
  return c.ui?.[token] || c.text;
}

/** B2b: a rétegrajzolók leképezése (a kirajzolt terület, X és Y), a görbék alatt. */
export interface LayerGeom {
  plot: { l: number; t: number; w: number; h: number };
  xOf: (x: number) => number;
  yOf: (v: number) => number;
  domain: [number, number];
  yRange: [number, number];
  colors: ChartColors;
}

/**
 * B2b: kiegészítő rétegek az alap XY-rajzolóhoz. Az `under` a rács után, a görbék alatt rajzol (a keretre vágva);
 * a `strip` saját sor a rajz fölött (a görbéket nem takarja), és ugyanazt az X-leképezést kapja (nagyítva is).
 */
export interface ChartLayers {
  under?: (ctx: CanvasRenderingContext2D, g: LayerGeom) => void;
  strip?: { height: number; draw: (ctx: CanvasRenderingContext2D, g: StripGeom) => void };
}

export interface StripGeom {
  /** A csík vízszintes kiterjedése (a rajz kerete szerint) és magassága. */
  l: number;
  w: number;
  h: number;
  xOf: (x: number) => number;
  domain: [number, number];
  colors: ChartColors;
}

/** B2b: a sáv alakú görbe (pl. szórássáv) kitöltésének átlátszósága. */
export const BAND_FILL_ALPHA = 0.14;

/** A görbe színe a vásznon: a `paint` (csatornaszín, időskála), ha van, különben a pont sorszáma. */
export function seriesStroke(c: ChartColors, s: ChartSeries): string {
  const byIndex = c.series[((s.colorIndex % SERIES_COUNT) + SERIES_COUNT) % SERIES_COUNT]!;
  return s.paint ? resolvePaint(c.tokens ?? {}, s.colorIndex, s.paint, byIndex) : byIndex;
}

/** A rajzolt terület leképezése; a kurzorréteg ebből rajzol, így nem kell az egész grafikont újrarajzolni. */
export interface ChartLayout {
  plot: { l: number; t: number; w: number; h: number };
  xOf: (x: number) => number;
  /** A rajz fölötti csíkok (sávnevek) leképezése, ha eltér a kurzorétól (a vízesés kurzora szeletenként máshol van). */
  stripX?: (x: number) => number;
  invX: (px: number) => number;
  /** A görbe pontja a vásznon (képpont), vagy `null`, ha nem rajzolható. */
  point: (s: ChartSeries, x: number, v: number) => [number, number] | null;
}

/** Saját rajzoló (pl. vízesés): ugyanazt a keretet, kurzort, jelmagyarázatot és állapotokat kapja. */
export type ChartPainter = (
  ctx: CanvasRenderingContext2D,
  w: number,
  h: number,
  colors: ChartColors,
  visible: ChartSeries[],
  domain: [number, number]
) => ChartLayout | null;

export type ChartState =
  | { kind: "ready" }
  | { kind: "loading" }
  | { kind: "empty"; text: string; action?: { label: string; onClick: () => void; testId?: string } }
  | { kind: "error"; text: string; onRetry?: () => void; testId?: string }
  | { kind: "blocked"; text: string };

export const PAD = { l: 50, r: 12, t: 10, b: 32 } as const;

/** A rajzolás közös része: tengelycím (a grafikonon belül, R20). */
export function drawAxisTitles(ctx: CanvasRenderingContext2D, c: ChartColors, w: number, h: number, x: string, y: string) {
  ctx.save();
  ctx.fillStyle = c.text;
  ctx.font = "11px Inter, system-ui, sans-serif";
  ctx.textAlign = "center";
  ctx.textBaseline = "alphabetic";
  ctx.fillText(x, PAD.l + (w - PAD.l - PAD.r) / 2, h - 4);
  ctx.translate(11, PAD.t + (h - PAD.t - PAD.b) / 2);
  ctx.rotate(-Math.PI / 2);
  ctx.textBaseline = "middle";
  ctx.fillText(y, 0, 0);
  ctx.restore();
}

/** A görbe vonalstílusa: szín a pontból, minta, vastagság és vonalvég a fajtából. */
export function applyStroke(ctx: CanvasRenderingContext2D, c: ChartColors, s: ChartSeries) {
  ctx.strokeStyle = seriesStroke(c, s);
  ctx.lineWidth = SERIES_WIDTH[s.kind];
  ctx.lineCap = SERIES_CAP[s.kind];
  ctx.setLineDash([...SERIES_DASH[s.kind]]);
  ctx.globalAlpha = s.alpha ?? 1;
}

/** Az alap XY-rajzoló: rács 1-2-5 (frekvencián 10-20-50, nagyítva 1-2-5), tengelycímek, görbék, jelölők. */
function xyPainter(
  xAxis: XAxisSpec,
  yAxis: YAxisSpec,
  markers: ReadonlyArray<{ x: number; y: number }> | undefined,
  shadeBelow: number | undefined,
  xZoomed: boolean,
  yZoomed: boolean,
  under?: ChartLayers["under"]
): ChartPainter {
  return (ctx, w, h, c, visible, domain) => {
    const [x0, x1] = domain;
    const plot = { l: PAD.l, t: PAD.t, w: w - PAD.l - PAD.r, h: h - PAD.t - PAD.b };
    const log = xAxis.kind === "logFreq";
    const px = (x: number) => (log ? Math.log10(x) : x);
    const p0 = px(x0);
    const span = Math.max(1e-12, px(x1) - p0);
    const xOf = (x: number) => plot.l + ((px(x) - p0) / span) * plot.w;
    const invX = (p: number) => {
      const u = p0 + ((p - plot.l) / plot.w) * span;
      return Math.max(x0, Math.min(x1, log ? Math.pow(10, u) : u));
    };
    const [lo, hi] = yAxis.range;
    const ySpan = Math.max(1e-12, hi - lo);
    // Nagyítatlan nézetben a korábbi leképezés marad (pixelazonos); Y-nagyításnál a vászon vágja a túllógó görbét.
    const yOf = (v: number) =>
      plot.t + ((hi - (yZoomed ? v : Math.max(lo, Math.min(hi, v)))) / ySpan) * plot.h;

    if (shadeBelow !== undefined && shadeBelow > x0) {
      ctx.save();
      ctx.globalAlpha = 0.35;
      ctx.fillStyle = c.grid;
      ctx.fillRect(plot.l, plot.t, Math.min(plot.w, xOf(shadeBelow) - plot.l), plot.h);
      ctx.restore();
    }

    ctx.font = "10px monospace";
    ctx.lineWidth = 1;
    ctx.setLineDash([]);
    ctx.textAlign = "center";
    ctx.textBaseline = "top";
    const linX = log ? null : niceTicks(x0, x1, 8);
    const xTicks = log
      ? xZoomed
        ? freqTicksForView(x0, x1, true)
        : freqTicks(x0, x1).map((f) => ({ value: f, label: freqTickLabel(f) }))
      : linX!.ticks.map((xv) => ({ value: xv, label: tickLabel(xv, linX!.step) }));
    const yt = yGrid(lo, hi, plot.h, yAxis.ticks);
    // B2: felirat nélküli, halvány mellékvonalak (frekvencián 30, 40, 60–90 Hz…; egyébként az 1-2-5 fél- vagy ötödlépés)
    const xMinor = log
      ? freqMinorTicks(x0, x1, xTicks.map((tk) => tk.value))
      : minorBetween(x0, x1, linX!.step);
    ctx.save();
    ctx.globalAlpha = MINOR_ALPHA;
    ctx.strokeStyle = c.grid;
    ctx.beginPath();
    for (const xv of xMinor) {
      const x = Math.round(xOf(xv)) + 0.5;
      ctx.moveTo(x, plot.t);
      ctx.lineTo(x, plot.t + plot.h);
    }
    for (const v of yt.minor) {
      const y = Math.round(yOf(v)) + 0.5;
      ctx.moveTo(plot.l, y);
      ctx.lineTo(plot.l + plot.w, y);
    }
    ctx.stroke();
    ctx.restore();
    for (const tk of xTicks) {
      const x = Math.round(xOf(tk.value)) + 0.5;
      ctx.strokeStyle = c.grid;
      ctx.beginPath();
      ctx.moveTo(x, plot.t);
      ctx.lineTo(x, plot.t + plot.h);
      ctx.stroke();
      ctx.fillStyle = c.text;
      ctx.fillText(tk.label, x, plot.t + plot.h + 4);
    }
    ctx.textAlign = "right";
    ctx.textBaseline = "middle";
    for (const v of yt.ticks) {
      const y = Math.round(yOf(v)) + 0.5;
      ctx.strokeStyle = Math.abs(v) < 1e-9 ? c.text : c.grid;
      ctx.beginPath();
      ctx.moveTo(plot.l, y);
      ctx.lineTo(plot.l + plot.w, y);
      ctx.stroke();
      ctx.fillStyle = c.text;
      ctx.fillText(yAxis.ticks ? String(v) : tickLabel(v, yt.step), plot.l - 5, y);
    }
    drawAxisTitles(ctx, c, w, h, xAxis.title, yAxis.title);

    ctx.save();
    ctx.beginPath();
    ctx.rect(plot.l, plot.t, plot.w, plot.h);
    ctx.clip();
    if (under) {
      ctx.save();
      under(ctx, { plot, xOf, yOf, domain: [x0, x1], yRange: [lo, hi], colors: c });
      ctx.restore();
      ctx.globalAlpha = 1;
      ctx.setLineDash([]);
    }
    // B2b: a sáv alakú görbék (közép ± érték) kitöltése a vonalak alatt; határvonal nélkül
    for (const s of visible) {
      if (!s.band) continue;
      fillBand(ctx, s, xOf, yOf, log, seriesStroke(c, s));
    }
    for (const s of visible) {
      if (s.band) continue;
      applyStroke(ctx, c, s);
      ctx.beginPath();
      let pen = false;
      let prev: number | null = null;
      const n = Math.min(s.x.length, s.y.length);
      for (let i = 0; i < n; i++) {
        const v = s.y[i];
        const xv = s.x[i]!;
        if (typeof v !== "number" || !Number.isFinite(v) || (log && !(xv > 0))) {
          pen = false;
          prev = null;
          continue;
        }
        if (s.wrap && prev !== null && Math.abs(v - prev) > 180) pen = false;
        const x = xOf(xv);
        const y = yOf(v);
        if (!pen) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
        pen = true;
        prev = v;
      }
      ctx.stroke();
    }
    ctx.globalAlpha = 1;
    ctx.setLineDash([]);
    if (markers) {
      ctx.fillStyle = c.mark;
      for (const m of markers) {
        ctx.beginPath();
        ctx.arc(xOf(m.x), yOf(m.y), 3, 0, Math.PI * 2);
        ctx.fill();
      }
    }
    ctx.restore();
    return {
      plot,
      xOf,
      invX,
      point: (s, x, v) => {
        // A sáv alakú görbe értéke a szélesség (±), nem hely a tengelyen: nincs kurzorpontja
        if (s.band) return null;
        if (yZoomed && (v < lo || v > hi)) return null;
        return [xOf(x), yOf(v)];
      },
    };
  };
}

/**
 * B2b: a `center ± y` sáv kitöltése a görbe színével (`BAND_FILL_ALPHA`). Ahol a közép vagy a szélesség hiányzik,
 * a sáv megszakad (a `null` pontoknál a görbe is megszakad).
 */
function fillBand(
  ctx: CanvasRenderingContext2D,
  s: ChartSeries,
  xOf: (x: number) => number,
  yOf: (v: number) => number,
  log: boolean,
  color: string
) {
  const center = s.band!.center;
  const n = Math.min(s.x.length, s.y.length, center.length);
  ctx.save();
  ctx.fillStyle = color;
  ctx.globalAlpha = BAND_FILL_ALPHA;
  let run: number[] = [];
  const flush = () => {
    if (run.length >= 2) {
      ctx.beginPath();
      run.forEach((i, k) => {
        const x = xOf(s.x[i]!);
        const y = yOf((center[i] as number) + (s.y[i] as number));
        if (k === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      });
      for (let k = run.length - 1; k >= 0; k--) {
        const i = run[k]!;
        ctx.lineTo(xOf(s.x[i]!), yOf((center[i] as number) - (s.y[i] as number)));
      }
      ctx.closePath();
      ctx.fill();
    }
    run = [];
  };
  for (let i = 0; i < n; i++) {
    const cv = center[i];
    const w = s.y[i];
    const ok = typeof cv === "number" && Number.isFinite(cv) && typeof w === "number" && Number.isFinite(w);
    if (!ok || (log && !(s.x[i]! > 0))) flush();
    else run.push(i);
  }
  flush();
  ctx.restore();
}

/** A beállított vízszintes tartomány az export megjegyzésében: „Tartomány: 10,0 Hz – 200 Hz”. */
export const rangeNote = (
  range: [number, number],
  kind: XAxisSpec["kind"],
  lang: string,
  t: (key: string, vars?: Record<string, string | number>) => string
) => t("chart.range.note", { range: `${formatX(range[0], kind, lang)} – ${formatX(range[1], kind, lang)}` });

/** A kurzorérték képernyőolvasónak legfeljebb ennyi ms-onként frissül (R20: legfeljebb 4/s). */
const STATUS_THROTTLE_MS = 250;

/**
 * Közös mérési grafikon (DESIGN.md 12. pont, R20): tengelycím egységgel, görbék `--series-*` színnel és
 * vonalmintával, kurzor (egér: követ, kattintás: rögzít; billentyű: ← → 1/48 oktáv, Shift 1/3 oktáv, Home/End;
 * érintés: húzás), jelmagyarázat jelölőnégyzettel és kurzorértékkel, állapotok a grafikon helyén, táblázat és
 * szövegexport a látható görbékből. Csak a kapott adatból rajzol; a kurzor külön vásznon, hogy egérmozgásra ne
 * kelljen mindent újrarajzolni. Rejtett vászon nem rajzol (R5), DPR ≤ 2, `ResizeObserver`.
 */
export function MeasureChart({
  testId,
  rangeId = testId,
  label,
  xAxis,
  yAxis,
  series,
  markers,
  shadeBelow,
  state = { kind: "ready" },
  heightClass = "h-[200px]",
  painter,
  cursor: cursorProp,
  onCursorChange,
  onPick,
  legend = true,
  exportName,
  exportNote,
  imageTitle,
  wheelZoom = "ctrl",
  className = "",
  layers,
  cursorStatus,
  imageRequest,
  exportText,
  legendList = true,
  cursorKey,
  hintExtra,
}: {
  /** A vászon `data-testid`-je; a többi elem ebből képzett (`-wrap`, `-legend`, `-state` …). */
  testId: string;
  /** A látható tartomány azonosítója: azonos értékkel két grafikon közös tartományt mutat (alap: `testId`). */
  rangeId?: string;
  /** A grafikon neve (képernyőolvasó). */
  label: string;
  xAxis: XAxisSpec;
  yAxis: YAxisSpec;
  series: ChartSeries[];
  markers?: ReadonlyArray<{ x: number; y: number }>;
  /** Az érvényes sáv alsó széle: alatta halvány sáv. */
  shadeBelow?: number;
  state?: ChartState;
  heightClass?: string;
  painter?: ChartPainter;
  /** Közös kurzor több grafikon között (pl. FDW amplitúdó + fázis); ha nincs, saját. */
  cursor?: number | null;
  onCursorChange?: (x: number) => void;
  /** A felhasználó kiválasztott egy X értéket: kattintás, koppintás vagy Enter (a puszta kurzormozgás nem az). */
  onPick?: (x: number) => void;
  legend?: boolean;
  /** A szövegexport és a kép fájlneve kiterjesztés nélkül; ha nincs, nincs Export és Kép gomb. */
  exportName?: string;
  /** J4b: opcionális megjegyzés a szöveges export első `#` sorába és a kép láblécébe (pl. megjelenítési simítás). */
  exportNote?: string;
  /** A kép címe, ha a grafikon neve (`label`) ahhoz túl hosszú. */
  imageTitle?: string;
  /** J3: „plain” = sima görgő is nagyít (nem görgethető asztali színpad), „ctrl” = csak Ctrl+görgő (alap). */
  wheelZoom?: ChartWheelZoom;
  /** F3: a gyökérelem további osztályai (pl. `flex-1 min-h-0`, hogy a grafikon kitöltse a színpadot). */
  className?: string;
  /** B2b: kiegészítő rétegek a görbék alatt és sávcsík a rajz fölött (csak az alap XY-rajzolóval). */
  layers?: ChartLayers;
  /** B2b: a kurzor helyének állapota (pl. a sáv állapota az okkal); a buborék utolsó sora és a kurzorsor vége. */
  cursorStatus?: (x: number) => string | null;
  /** Ha a szám változik, megnyílik a grafikon képablaka (közös eszközsorhoz, ahol a grafikon saját sora nem látszik). */
  imageRequest?: number;
  /**
   * B2b: saját szövegexport (ha a görbék oszlopain túl más is kell, pl. állapot és ok soronként). A `range` a beállított
   * vízszintes tartomány, vagy `null`, ha a teljes látszik.
   */
  exportText?: (range: [number, number] | null) => string;
  /** Hamis: a görbék felsorolása nélkül (sok szeletből álló felületnél); a kurzorsor és az eszközök maradnak. */
  legendList?: boolean;
  /** Saját rajzolónál a kurzor második koordinátája (pl. a vízesés szelete): a változására a kurzorréteg újrarajzol. */
  cursorKey?: number;
  /** Saját rajzolónál a súgósor eleje (pl. a kurzor második irányának billentyűi). */
  hintExtra?: string;
}) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const hiddenMap = useChartPrefs((s) => s.hidden);
  const toggleHidden = useChartPrefs((s) => s.toggleHidden);
  const tableOn = useChartPrefs((s) => s.table[testId] ?? false);
  const setTable = useChartPrefs((s) => s.setTable);
  const savedZoom = useChartPrefs((s) => s.zoom[rangeId]);
  const setZoom = useChartPrefs((s) => s.setZoom);
  const isHidden = (id: string) =>
    series.length > 1 && isSeriesHidden(hiddenMap, testId, id, series.find((s) => s.id === id)?.defaultHidden);
  const visible = series.filter((s) => !isHidden(s.id));

  const domain = useMemo(() => xDomain(xAxis, series), [xAxis, series]);
  // Saját rajzolónál (pl. vízesés / CSD) a nagyítás ki van kapcsolva (J3).
  const canZoom = !painter;
  // B3: a csomagolt (±180°-os) fázison a függőleges tengely értelme rögzített, ott csak X nagyít.
  const yZoomable = canZoom && !series.some((s) => s.wrap);
  const axes: ChartAxes = { kind: xAxis.kind, domain, yRange: yAxis.range, yUnit: yAxis.unit, yFixed: !yZoomable };
  const view = useChartView(rangeId, axes);
  // A görgő és a húzás a teljes tartományon belül mozog; ez a „Tartomány” ablakból az alapnál szélesebb is lehet
  const { fullX, fullY } = view;
  const viewDomain = canZoom ? view.x : domain;
  const xSet = canZoom && view.xSet;
  const ySet = canZoom && view.ySet;
  const isZoomed = xSet || ySet;
  const effectiveYAxis: YAxisSpec = useMemo(
    () => (ySet ? { ...yAxis, range: view.y, ticks: undefined } : yAxis),
    // eslint-disable-next-line react-hooks/exhaustive-deps
    [yAxis, ySet, view.y[0], view.y[1]]
  );
  // J3 javítókör: szinkron frissülő nagyítási ref, hogy az egy képkockába eső görgő- és csippentésesemények
  // ne a legutóbbi render elavult állapotából számoljanak.
  const zoomRef = useRef<ChartZoomState>(resetChartZoom());
  zoomRef.current = { ...savedZoom, x: view.zoomX, y: yZoomable ? view.zoomY : (savedZoom?.y ?? null) };
  const commitZoom = (next: Pick<ChartZoomState, "x" | "y">) => {
    zoomRef.current = { ...zoomRef.current, x: next.x, y: next.y };
    setZoom(rangeId, zoomRef.current);
  };
  const resetZoom = () => {
    zoomRef.current = resetChartZoom();
    setZoom(rangeId, null);
  };

  const hasData = domain !== null && series.some((s) => s.y.some((v) => typeof v === "number"));
  const stateBox = state.kind === "empty" || state.kind === "error" || state.kind === "blocked";
  const loading = state.kind === "loading";
  const showCanvas = hasData && !stateBox && !tableOn;
  const isFreq = xAxis.kind === "logFreq";

  const cursorPrefs = useChartPrefs((s) => s.cursor);
  const phone = useMediaQuery(PHONE_QUERY);
  const notation = resolveNotation(cursorPrefs.notation, lang);
  const bandsOn = isFreq && (cursorPrefs.bandsOn ?? !phone);
  const bandLabel = bandsOn ? (id: string) => t(`chart.band.${id}`) : null;
  const [settingsOpen, setSettingsOpen] = useState(false);
  const [imageOpen, setImageOpen] = useState(false);
  const imageRequestSeen = useRef(imageRequest);
  useEffect(() => {
    if (imageRequest === imageRequestSeen.current) return;
    imageRequestSeen.current = imageRequest;
    if (imageRequest !== undefined) setImageOpen(true);
  }, [imageRequest]);

  const [ownCursor, setOwnCursor] = useState<number | null>(null);
  const [locked, setLocked] = useState(false);
  const controlled = cursorProp !== undefined;
  const rawCursor = controlled ? cursorProp : ownCursor;
  const cursor =
    domain === null
      ? null
      : Math.max(domain[0], Math.min(domain[1], rawCursor ?? defaultCursor(xAxis.kind, domain)));
  const setCursor = (x: number) => {
    if (!controlled) setOwnCursor(x);
    onCursorChange?.(x);
  };

  const wrapRef = useRef<HTMLDivElement | null>(null);
  const baseRef = useRef<HTMLCanvasElement | null>(null);
  const overRef = useRef<HTMLCanvasElement | null>(null);
  const layoutRef = useRef<ChartLayout | null>(null);
  const colorsRef = useRef<ChartColors | null>(null);
  const draggingRef = useRef(false);
  /** J3: aktív nem-egér mutatók (kétujjas telefonos csippentéshez). */
  const pointersRef = useRef<Map<number, { x: number; y: number }>>(new Map());
  /** Csippentés kezdeti állapota: a nagyítás mindig ehhez képest számolódik (eseményszámtól függetlenül). */
  const pinchRef = useRef<{
    startDist: number;
    startX: [number, number] | null;
    startFrac: number;
    startY: [number, number] | null;
    startFracY: number;
  } | null>(null);
  /** Az első ujj érintése előtti kurzor és rögzítés: ha 2. ujj érkezik (csippentés), ide áll vissza. */
  const preTouchCursorRef = useRef<{ ownCursor: number | null; cursor: number | null; locked: boolean } | null>(null);
  /** B3: egeres húzás (nagyítva eltolás); a kezdő nagyításhoz képest számol, így nem gyűlik a kerekítési hiba. */
  const mouseDragRef = useRef<{ id: number; x0: number; y0: number; start: ChartZoomState; moved: boolean } | null>(null);
  /** Húzás után a böngésző még küld egy `click`-et: az nem válthatja a rögzítést. */
  const suppressClickRef = useRef(false);
  /** B2: a rögzítés magassága (képpont a kereten belül): a vízszintes szálkereszt az ehhez legközelebbi görbén áll. */
  const lockYRef = useRef<number | null>(null);
  /** A rögzítéskor kiválasztott (kiemelt) görbe: nagyítás és eltolás után is ugyanaz marad. */
  const lockSeriesRef = useRef<string | null>(null);
  const [panning, setPanning] = useState(false);
  const [hover, setHover] = useState(false);
  /** Az egér magassága a kereten belül (a buborék ehhez igazodik); rögzítéskor a rögzítés magassága. */
  const [pointerY, setPointerY] = useState<number | null>(null);
  /** Görgős nagyítás után a buborék rejtve marad a következő egérmozgásig. */
  const [wheelHide, setWheelHide] = useState(false);
  const [layoutGen, setLayoutGen] = useState(0);

  const paint =
    painter ??
    xyPainter(xAxis, effectiveYAxis, markers, shadeBelow, xSet, ySet, layers?.under);
  const topStrip = !painter ? (layers?.strip ?? null) : null;
  const hiddenSig = series.map((s) => (isHidden(s.id) ? "0" : "1")).join("");

  // Alapréteg: rács, tengelyek, görbék. Adat-, nagyítás-, méret- és témaváltáskor rajzol újra.
  useEffect(() => {
    const wrap = wrapRef.current;
    const base = baseRef.current;
    const over = overRef.current;
    if (!showCanvas || !wrap || !base || !over || !viewDomain) return;
    const draw = () => {
      const box = chartInnerBox(wrap);
      const w = Math.floor(box.width);
      const h = Math.floor(box.height);
      if (w < 40 || h < 40) return; // rejtett vagy összecsukott: nem rajzol (R5)
      const dpr = Math.min(2, window.devicePixelRatio || 1);
      for (const cv of [base, over]) {
        if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(h * dpr)) {
          cv.width = Math.round(w * dpr);
          cv.height = Math.round(h * dpr);
        }
      }
      const ctx = base.getContext("2d");
      if (!ctx) return;
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      const colors = readColors();
      colorsRef.current = colors;
      ctx.globalAlpha = 1;
      ctx.fillStyle = colors.bg;
      ctx.fillRect(0, 0, w, h);
      layoutRef.current = paintChart(paint, ctx, w, h, colors, visible, viewDomain, bandLabel, topStrip);
      setLayoutGen((g) => g + 1);
    };
    draw();
    const ro = new ResizeObserver(draw);
    ro.observe(wrap);
    // Témaváltás: a `data-theme` attribútum változására újrarajzolunk.
    const mo = new MutationObserver(draw);
    mo.observe(document.documentElement, { attributes: true, attributeFilter: ["data-theme", "class", "style"] });
    return () => {
      ro.disconnect();
      mo.disconnect();
    };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [
    showCanvas,
    series,
    hiddenSig,
    viewDomain?.[0],
    viewDomain?.[1],
    effectiveYAxis.range[0],
    effectiveYAxis.range[1],
    effectiveYAxis.title,
    xAxis.title,
    markers,
    painter,
    bandsOn,
    lang,
    xSet,
    ySet,
    layers,
  ]);

  // J3: nem passzív görgőfigyelő a vásznon, hogy nagyításkor a `preventDefault` valóban megállítsa az oldal görgetését.
  const wheelStateRef = useRef({
    canZoom,
    yZoomable,
    wheelZoom,
    domain: fullX,
    yRange: fullY,
    axisKind: xAxis.kind,
    commitZoom,
    hideBubble: () => {},
  });
  wheelStateRef.current = {
    canZoom,
    yZoomable,
    wheelZoom,
    domain: fullX,
    yRange: fullY,
    axisKind: xAxis.kind,
    commitZoom,
    hideBubble: () => setWheelHide(true),
  };

  useEffect(() => {
    const wrap = wrapRef.current;
    if (!showCanvas || !wrap) return;
    const onWheel = (e: WheelEvent) => {
      const s = wheelStateRef.current;
      if (!s.canZoom || !s.domain) return;
      const rawDelta = Math.abs(e.deltaY) >= Math.abs(e.deltaX) ? e.deltaY : e.deltaX;
      if (rawDelta === 0) return;
      const dir = rawDelta > 0 ? 1 : -1;
      const factor = dir < 0 ? CHART_ZOOM_FACTOR : 1 / CHART_ZOOM_FACTOR;
      const rect = chartInnerBox(wrap);
      const plot = layoutRef.current?.plot ?? {
        l: PAD.l,
        t: PAD.t,
        w: Math.max(1, rect.width - PAD.l - PAD.r),
        h: Math.max(1, rect.height - PAD.t - PAD.b),
      };
      const xFrac = Math.max(0, Math.min(1, (e.clientX - rect.left - plot.l) / Math.max(1, plot.w)));
      const yFracFromBottom = 1 - Math.max(0, Math.min(1, (e.clientY - rect.top - plot.t) / Math.max(1, plot.h)));
      const cur = zoomRef.current;
      // B3: a nagyító mozdulat mindkét tengelyt nagyítja a kurzor körül (X log-térben, Y lineárisan); a csomagolt
      // fázison csak X-et. Nagyítás közben az értékbuborék eltűnik, a következő egérmozgásra visszajön.
      const zoomBoth = () => {
        e.preventDefault();
        const nextX = zoomXRange(s.domain!, cur.x, xFrac, factor, s.axisKind);
        const nextY = s.yZoomable ? zoomYRange(s.yRange, cur.y, yFracFromBottom, factor) : cur.y;
        s.commitZoom({ x: nextX, y: nextY });
        s.hideBubble();
      };

      if (e.ctrlKey && e.shiftKey) {
        e.preventDefault();
        if (!s.yZoomable) return;
        const nextY = zoomYRange(s.yRange, cur.y, yFracFromBottom, factor);
        s.commitZoom({ x: cur.x, y: nextY });
        s.hideBubble();
        return;
      }
      if (e.ctrlKey) {
        // A Ctrl+görgő (az érintőpados csippentés is ilyen eseményként érkezik) mindkét módban mindkét tengelyt
        // nagyítja, mint a sima görgő (a tulajdonos döntése, 2026-12-20). Külön csak-X görgős mozdulat nincs.
        zoomBoth();
        return;
      }
      if (e.shiftKey) {
        if (cur.x !== null) {
          e.preventDefault();
          const nextX = panXRange(s.domain, cur.x, dir * CHART_PAN_STEP, s.axisKind);
          s.commitZoom({ x: nextX, y: cur.y });
        } else if (s.wheelZoom === "plain") {
          e.preventDefault();
        }
        return;
      }
      if (!e.altKey && !e.metaKey && s.wheelZoom === "plain") zoomBoth();
    };
    wrap.addEventListener("wheel", onWheel, { passive: false });
    return () => wrap.removeEventListener("wheel", onWheel);
  }, [showCanvas]);

  // Kurzorréteg: függőleges vonal és pont minden látható görbén. Ha a kurzor a nagyított sávon kívül van, nem rajzol.
  useEffect(() => {
    const over = overRef.current;
    const L = layoutRef.current;
    const c = colorsRef.current;
    if (!showCanvas || !over || !L || !c) return;
    const ctx = over.getContext("2d");
    if (!ctx) return;
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.clearRect(0, 0, over.width, over.height);
    if (cursor === null || !viewDomain || cursor < viewDomain[0] || cursor > viewDomain[1]) return;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    const x = Math.round(L.xOf(cursor)) + 0.5;
    if (x < L.plot.l - 0.5 || x > L.plot.l + L.plot.w + 0.5) return;
    ctx.strokeStyle = c.strong;
    ctx.globalAlpha = locked ? 0.9 : 0.55;
    ctx.lineWidth = 1;
    ctx.setLineDash(locked ? [] : [3, 3]);
    ctx.beginPath();
    ctx.moveTo(x, L.plot.t);
    ctx.lineTo(x, L.plot.t + L.plot.h);
    ctx.stroke();
    ctx.setLineDash([]);
    ctx.globalAlpha = 1;
    const pts: Array<{ id: string; v: number; y: number }> = [];
    for (const s of visible) {
      const v = valueAt(s, cursor, xAxis.kind);
      if (v === null) continue;
      const p = L.point(s, cursor, v);
      if (!p) continue;
      pts.push({ id: s.id, v, y: p[1] });
      ctx.beginPath();
      ctx.arc(p[0], p[1], 3.5, 0, Math.PI * 2);
      ctx.fillStyle = seriesStroke(c, s);
      ctx.fill();
      ctx.lineWidth = 1.5;
      ctx.strokeStyle = c.bg;
      ctx.stroke();
    }
    // B2: rögzített kurzornál vízszintes szálkereszt a kiemelt (a rögzítés magasságához legközelebbi) görbe
    // értékénél, és kis értékcímke az Y-tengelyen. A saját rajzolójú grafikonon (vízesés) a magasság nem érték.
    if (!locked) lockSeriesRef.current = null;
    if (locked && !painter && pts.length > 0) {
      const ly = lockYRef.current;
      // A kiemelt görbét a rögzítés pillanatában választjuk ki, utána megtartjuk (nagyítás és eltolás után is).
      const kept = lockSeriesRef.current === null ? undefined : pts.find((p) => p.id === lockSeriesRef.current);
      const hl =
        kept ?? (ly === null ? pts[0]! : pts.reduce((a, b) => (Math.abs(b.y - ly) < Math.abs(a.y - ly) ? b : a)));
      lockSeriesRef.current = hl.id;
      const y = Math.round(hl.y) + 0.5;
      ctx.strokeStyle = c.strong;
      ctx.globalAlpha = 0.9;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(L.plot.l, y);
      ctx.lineTo(L.plot.l + L.plot.w, y);
      ctx.stroke();
      ctx.globalAlpha = 1;
      const tag = formatValue(hl.v, { ...effectiveYAxis, unit: "" }, lang);
      ctx.font = "10px monospace";
      ctx.fillStyle = c.strong;
      ctx.fillRect(1, y - 7, L.plot.l - 2, 14);
      ctx.fillStyle = c.bg;
      ctx.textAlign = "right";
      ctx.textBaseline = "middle";
      ctx.fillText(tag, L.plot.l - 4, y);
    }
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [showCanvas, cursor, cursorKey, locked, layoutGen, viewDomain?.[0], viewDomain?.[1], lang]);

  const note = isFreq && cursorPrefs.noteOn && cursor !== null ? formatNote(cursor, cursorPrefs.tuningHz, notation) : "";
  const statusAtCursor = cursor !== null && cursorStatus && hasData ? cursorStatus(cursor) : null;
  const cursorText =
    cursor === null
      ? ""
      : t("chart.cursor", { x: formatX(cursor, xAxis.kind, lang) }) +
        (note ? ` · ${note}` : "") +
        (statusAtCursor ? ` · ${statusAtCursor}` : "");
  // A sáv alakú görbe értéke a fél szélesség: „±12,3°” (előjel nélkül)
  const fmtSeries = (s: ChartSeries, v: number, axis: YAxisSpec) =>
    s.band ? `±${formatValue(Math.abs(v), { ...axis, signed: false }, lang)}` : formatValue(v, axis, lang);
  const items: LegendItem[] = (legendList ? series : []).map((s) => {
    const v = cursor === null ? null : valueAt(s, cursor, xAxis.kind);
    return {
      id: s.id,
      label: s.label,
      colorIndex: s.colorIndex,
      paint: s.paint,
      kind: s.kind,
      area: !!s.band,
      value: v === null ? null : fmtSeries(s, v, yAxis),
    };
  });

  // Képernyőolvasó: a kurzor értékei ritkítva (legfeljebb 4/s).
  const liveText = hasData
    ? `${cursorText}: ${items
        .filter((it) => !isHidden(it.id))
        .map((it) => `${it.label} ${it.value ?? "–"}`)
        .join("; ")}`
    : "";
  const [statusText, setStatusText] = useState("");
  const lastStatusAt = useRef(0);
  useEffect(() => {
    const wait = STATUS_THROTTLE_MS - (Date.now() - lastStatusAt.current);
    const apply = () => {
      lastStatusAt.current = Date.now();
      setStatusText(liveText);
    };
    if (wait <= 0) {
      apply();
      return;
    }
    const id = window.setTimeout(apply, wait);
    return () => window.clearTimeout(id);
  }, [liveText]);

  const xFromEvent = (e: PointerEvent<HTMLDivElement>): number | null => {
    const L = layoutRef.current;
    const wrap = wrapRef.current;
    if (!L || !wrap) return null;
    return L.invX(e.clientX - chartInnerBox(wrap).left);
  };
  const plotRect = () => {
    const wrap = wrapRef.current;
    const rect = wrap ? chartInnerBox(wrap) : undefined;
    const plot = layoutRef.current?.plot ?? {
      l: PAD.l,
      t: PAD.t,
      w: Math.max(1, (rect?.width ?? 0) - PAD.l - PAD.r),
      h: Math.max(1, (rect?.height ?? 0) - PAD.t - PAD.b),
    };
    return { rect, plot };
  };
  const onPointerMove = (e: PointerEvent<HTMLDivElement>) => {
    if (e.pointerType === "mouse") {
      const d = mouseDragRef.current;
      if (d && d.id === e.pointerId && canZoom && fullX) {
        const dx = e.clientX - d.x0;
        const dy = e.clientY - d.y0;
        // B3: nagyítva a 4 px-nél nagyobb húzás eltolja a képet (mindkét irányba); kisebb mozgás kattintás marad.
        if (!d.moved && isZoomed && Math.hypot(dx, dy) > DRAG_THRESHOLD_PX) {
          d.moved = true;
          setPanning(true);
        }
        if (d.moved) {
          const { plot } = plotRect();
          const nextX = panXRange(fullX, d.start.x, -dx / Math.max(1, plot.w), xAxis.kind);
          const nextY = yZoomable ? panYRange(fullY, d.start.y, dy / Math.max(1, plot.h)) : zoomRef.current.y;
          commitZoom({ x: nextX, y: nextY });
          return;
        }
      }
      setHover(true);
      if (wheelHide) setWheelHide(false);
      if (locked) return;
      const wrap = wrapRef.current;
      if (wrap) setPointerY(e.clientY - chartInnerBox(wrap).top);
      const x = xFromEvent(e);
      if (x !== null) setCursor(x);
      return;
    }
    if (!pointersRef.current.has(e.pointerId)) return;
    pointersRef.current.set(e.pointerId, { x: e.clientX, y: e.clientY });
    if (canZoom && fullX && pointersRef.current.size >= 2 && pinchRef.current) {
      const pts = [...pointersRef.current.values()];
      const p1 = pts[0]!;
      const p2 = pts[1]!;
      const dist = Math.hypot(p2.x - p1.x, p2.y - p1.y);
      if (pinchRef.current.startDist > 4 && dist > 4) {
        // A csippentés mindig a kezdeti távolsághoz és tartományhoz képest számol (egy képkockában több move esetén is pontos).
        // B3: mindkét tengelyt nagyítja a két ujj közepe körül (a csomagolt fázison csak X-et).
        const pr = pinchRef.current;
        const factor = dist / pr.startDist;
        const nextX = zoomXRange(fullX, pr.startX, pr.startFrac, factor, xAxis.kind);
        const nextY = yZoomable ? zoomYRange(fullY, pr.startY, pr.startFracY, factor) : zoomRef.current.y;
        commitZoom({ x: nextX, y: nextY });
      }
      return;
    }
    if (!draggingRef.current) return;
    const x = xFromEvent(e);
    if (x !== null) setCursor(x);
  };
  const onPointerDown = (e: PointerEvent<HTMLDivElement>) => {
    if (e.pointerType === "mouse") {
      suppressClickRef.current = false;
      if (e.button !== 0) return;
      mouseDragRef.current = { id: e.pointerId, x0: e.clientX, y0: e.clientY, start: zoomRef.current, moved: false };
      if (isZoomed) e.currentTarget.setPointerCapture?.(e.pointerId);
      return;
    }
    pointersRef.current.set(e.pointerId, { x: e.clientX, y: e.clientY });
    e.currentTarget.setPointerCapture?.(e.pointerId);
    if (canZoom && pointersRef.current.size === 2) {
      // Kétujjas csippentés: leállítjuk az egyujjas kurzorhúzást, visszaállítjuk az 1. ujj előtti kurzort és rögzítést.
      draggingRef.current = false;
      const saved = preTouchCursorRef.current;
      if (saved) {
        preTouchCursorRef.current = null;
        setLocked(saved.locked);
        if (!controlled) setOwnCursor(saved.ownCursor);
        else if (saved.cursor !== null) onCursorChange?.(saved.cursor);
      }
      const pts = [...pointersRef.current.values()];
      const p1 = pts[0]!;
      const p2 = pts[1]!;
      const startDist = Math.hypot(p2.x - p1.x, p2.y - p1.y);
      const midX = (p1.x + p2.x) / 2;
      const midY = (p1.y + p2.y) / 2;
      let startFrac = 0.5;
      let startFracY = 0.5;
      const { rect, plot } = plotRect();
      if (rect) {
        startFrac = Math.max(0, Math.min(1, (midX - rect.left - plot.l) / Math.max(1, plot.w)));
        startFracY = 1 - Math.max(0, Math.min(1, (midY - rect.top - plot.t) / Math.max(1, plot.h)));
      }
      pinchRef.current = { startDist, startX: zoomRef.current.x, startFrac, startY: zoomRef.current.y, startFracY };
      return;
    }
    if (pointersRef.current.size === 1) {
      preTouchCursorRef.current = { ownCursor, cursor, locked };
      draggingRef.current = true;
      const x = xFromEvent(e);
      if (x !== null) setCursor(x);
      const wrap = wrapRef.current;
      if (wrap) lockYRef.current = e.clientY - chartInnerBox(wrap).top;
      lockSeriesRef.current = null;
      setLocked(true);
    }
  };
  const onPointerEnd = (e: PointerEvent<HTMLDivElement>) => {
    if (e.pointerType === "mouse") {
      const d = mouseDragRef.current;
      if (d && d.id === e.pointerId) {
        if (d.moved) {
          suppressClickRef.current = true;
          setPanning(false);
        }
        mouseDragRef.current = null;
      }
      return;
    }
    pointersRef.current.delete(e.pointerId);
    if (pointersRef.current.size < 2) pinchRef.current = null;
    if (pointersRef.current.size === 0) {
      if (draggingRef.current && e.type === "pointerup" && cursor !== null) onPick?.(cursor);
      draggingRef.current = false;
      preTouchCursorRef.current = null;
    }
  };
  const onClick = (e: ReactMouseEvent<HTMLDivElement>) => {
    const pt = (e.nativeEvent as Partial<globalThis.PointerEvent>).pointerType;
    if (pt && pt !== "mouse") return;
    // B3: a húzás (eltolás) végén érkező kattintás nem vált rögzítést.
    if (suppressClickRef.current) {
      suppressClickRef.current = false;
      return;
    }
    const L = layoutRef.current;
    const wrap = wrapRef.current;
    if (wrap) {
      const y = e.clientY - chartInnerBox(wrap).top;
      lockYRef.current = y;
      setPointerY(y);
    }
    lockSeriesRef.current = null;
    setLocked(!locked);
    if (L && wrap) {
      const x = L.invX(e.clientX - chartInnerBox(wrap).left);
      setCursor(x);
      onPick?.(x);
    }
  };
  const onPointerLeave = (e: PointerEvent<HTMLDivElement>) => {
    if (e.pointerType === "mouse") setHover(false);
  };
  const onDoubleClick = () => {
    if (canZoom && isZoomed) resetZoom();
  };
  const onKeyDown = (e: KeyboardEvent<HTMLDivElement>) => {
    if (!domain || !viewDomain || cursor === null) return;
    let next: number | null = null;
    if (e.key === "ArrowRight") {
      next =
        xAxis.kind === "logFreq"
          ? stepCursor(cursor, 1, e.shiftKey, "logFreq", domain)
          : Math.min(domain[1], cursor + (viewDomain[1] - viewDomain[0]) / (e.shiftKey ? 20 : 200));
    } else if (e.key === "ArrowLeft") {
      next =
        xAxis.kind === "logFreq"
          ? stepCursor(cursor, -1, e.shiftKey, "logFreq", domain)
          : Math.max(domain[0], cursor - (viewDomain[1] - viewDomain[0]) / (e.shiftKey ? 20 : 200));
    } else if (e.key === "Home") next = viewDomain[0];
    else if (e.key === "End") next = viewDomain[1];
    else if (e.key === "Enter" && onPick) {
      e.preventDefault();
      onPick(cursor);
      return;
    }
    else if (e.key === "Escape" && locked) {
      setLocked(false);
      e.preventDefault();
      e.stopPropagation();
      return;
    }
    if (next === null) return;
    e.preventDefault();
    setCursor(next);
    setLocked(true);
  };

  const descId = useId();
  const visibleWithData = visible.filter((s) => s.y.length > 0);
  const description = t("chart.desc", { n: visibleWithData.length });
  // A beállított tartomány a táblázatban és a szövegexportban is érvényes; a fájl első sora kiírja
  const cut = canZoom ? view.cut : null;
  const tableSeries = cut ? clipSeries(visibleWithData, cut) : visibleWithData;
  const doExport = () => {
    if (!exportName) return;
    const note = [exportNote, cut && rangeNote(cut, xAxis.kind, lang, t)].filter(Boolean).join(" · ") || undefined;
    triggerTextDownload(
      `${exportName}.txt`,
      exportText ? exportText(cut) : buildExportText(tableSeries, xAxis.kind, xAxis.title, yAxis.title, note)
    );
  };

  const imageSource = (): ChartImageSource => {
    const d = viewDomain!;
    const rangeText = !painter
      ? `${formatX(d[0], xAxis.kind, lang)} – ${formatX(d[1], xAxis.kind, lang)}, ${formatValue(effectiveYAxis.range[0], effectiveYAxis, lang)} – ${formatValue(effectiveYAxis.range[1], effectiveYAxis, lang)}`
      : null;
    return {
      painter: paint,
      series: visibleWithData,
      domain: d,
      axisKind: xAxis.kind,
      yRange: effectiveYAxis.range,
      bandLabel,
      topStrip,
      title: imageTitle ?? label,
      legend: painter ? null : { more: (n) => t("chart.more", { n }) },
      cursor:
        locked && cursor !== null && cursor >= d[0] && cursor <= d[1]
          ? { x: cursor, text: cursorText, value: (v) => formatValue(v, effectiveYAxis, lang) }
          : null,
      rangeText,
      exportNote: exportNote ?? null,
    };
  };

  const actions = hasData && !stateBox && (
    <>
      {canZoom && isZoomed && !tableOn && (
        <button
          type="button"
          className="aq-btn aq-btn-ghost h-[24px] px-2 text-[11px]"
          onClick={resetZoom}
          data-testid={`${testId}-zoom-reset`}
        >
          {t("zoom.fullView")}
        </button>
      )}
      {canZoom && (
        <ChartRangeButton
          chartId={rangeId}
          testId={testId}
          axes={axes}
          xTitle={xAxis.title}
          yTitle={yAxis.title}
          series={visibleWithData}
          t={t}
        />
      )}
      <button
        type="button"
        className="aq-btn aq-btn-ghost h-[24px] px-2 text-[11px]"
        aria-pressed={tableOn}
        onClick={() => setTable(testId, !tableOn)}
        data-testid={`${testId}-table-toggle`}
      >
        {t("chart.table")}
      </button>
      {exportName && (
        <button
          type="button"
          className="aq-btn aq-btn-ghost h-[24px] px-2 text-[11px]"
          onClick={doExport}
          data-testid={`${testId}-export`}
        >
          {t("chart.export")}
        </button>
      )}
      {exportName && (
        <button
          type="button"
          className="aq-btn aq-btn-ghost h-[24px] px-2 text-[11px]"
          onClick={() => setImageOpen(true)}
          data-testid={`${testId}-image`}
        >
          {t("chart.image")}
        </button>
      )}
      {isFreq && (
        <button
          type="button"
          className="aq-btn aq-btn-ghost h-[24px] px-2 text-[11px]"
          aria-expanded={settingsOpen}
          onClick={() => setSettingsOpen((v) => !v)}
          data-testid={`${testId}-cursor-toggle`}
        >
          {t("chart.cursorSettings")}
        </button>
      )}
    </>
  );

  // B2: értékbuborék a kurzornál (csak vizuális, `aria-hidden`: a felolvasó a `role="status"` sort kapja). Az X
  // érték és minden látható görbe értéke a görbe színével, legfeljebb `BUBBLE_MAX_ROWS` sor, utána „+N”. Egér
  // fölötte vagy rögzített kurzornál látszik; húzás, görgős nagyítás közben és telefonon nem. A saját rajzolójú
  // grafikonon (vízesés) nincs: ott a függőleges hely nem érték, és a szeletek száma nem fér el.
  const L = layoutRef.current;
  let bubble: ReactNode = null;
  if (
    L &&
    showCanvas &&
    !painter &&
    !phone &&
    !loading &&
    !panning &&
    !wheelHide &&
    (hover || locked) &&
    cursor !== null &&
    viewDomain &&
    cursor >= viewDomain[0] &&
    cursor <= viewDomain[1] &&
    visible.length > 0
  ) {
    void layoutGen; // a layout a legutóbbi alaprajzból jön; a `layoutGen` frissíti
    const px = L.xOf(cursor);
    const right = L.plot.l + L.plot.w;
    const estW = statusAtCursor ? Math.max(BUBBLE_EST_W, statusAtCursor.length * 6.5) : BUBBLE_EST_W;
    const flip = px + BUBBLE_GAP + estW > right;
    // B2b: az állapotsor a buborék utolsó sora, és beleszámít a legfeljebb 4 sorba (R20)
    const rows = visible.slice(0, BUBBLE_MAX_ROWS - (statusAtCursor ? 1 : 0));
    const rest = visible.length - rows.length;
    const estH = 22 + (rows.length + (rest > 0 ? 1 : 0) + (statusAtCursor ? 1 : 0)) * 16;
    const y0 = pointerY ?? L.plot.t;
    const top = Math.max(L.plot.t + 2, Math.min(y0 + 12, L.plot.t + L.plot.h - estH));
    bubble = (
      <div
        aria-hidden="true"
        className="pointer-events-none absolute z-10 flex flex-col gap-0.5 rounded-sm border border-border bg-surface-1 px-2 py-1 text-[11px] font-mono tabular-nums whitespace-nowrap shadow-sm"
        style={flip ? { right: right + PAD.r - px + BUBBLE_GAP, top } : { left: px + BUBBLE_GAP, top }}
        data-testid={`${testId}-bubble`}
        data-side={flip ? "left" : "right"}
      >
        <span className="text-ink" data-testid={`${testId}-bubble-x`}>
          {formatX(cursor, xAxis.kind, lang)}
        </span>
        {rows.map((s) => {
          const v = valueAt(s, cursor, xAxis.kind);
          return (
            <span key={s.id} className="flex items-center gap-1.5" data-testid={`${testId}-bubble-${s.id}`}>
              <SeriesSwatch colorIndex={s.colorIndex} kind={s.kind} paint={s.paint} area={!!s.band} />
              <span className="font-semibold" style={{ color: paintCss(s.colorIndex, s.paint) }}>
                {v === null ? "–" : fmtSeries(s, v, effectiveYAxis)}
              </span>
            </span>
          );
        })}
        {rest > 0 && (
          <span className="text-ink-muted" data-testid={`${testId}-bubble-more`}>
            +{rest}
          </span>
        )}
        {statusAtCursor && (
          <span className="text-ink font-sans" data-testid={`${testId}-bubble-status`}>
            {statusAtCursor}
          </span>
        )}
      </div>
    );
  }

  // A túlcsordulást ágonként adjuk meg: a grafikon és az állapotdoboz vág, a táblázat görget. Ha a közös osztályban
  // `overflow-hidden` is van, a táblázat `overflow-auto`-ja hatástalan (a CSS-sorrend dönt), és a táblázat nem görget.
  const frameCls = `relative w-full ${heightClass} rounded-sm border border-border bg-surface-0`;

  let body;
  if (stateBox || !hasData) {
    const errorState = state.kind === "error" ? state : null;
    body = (
      <div className={`${frameCls} overflow-hidden flex items-center justify-center p-3`} data-testid={`${testId}-wrap`}>
        <div
          className="flex flex-col items-center gap-2 text-center text-ink-muted max-w-[44ch]"
          data-testid={`${testId}-state`}
          data-state={stateBox ? state.kind : loading ? "loading" : "empty"}
        >
          {errorState ? (
            <>
              <span className="flex items-center gap-1.5 text-ink" role="alert" data-testid={errorState.testId}>
                <AlertTriangle size={13} className="text-danger shrink-0" aria-hidden="true" />
                {errorState.text}
              </span>
              {errorState.onRetry && (
                <button
                  type="button"
                  className="aq-btn h-[26px] px-3 text-[11px]"
                  onClick={errorState.onRetry}
                  data-testid={`${testId}-retry`}
                >
                  <RotateCcw size={12} aria-hidden="true" />
                  <span>{t("chart.retry")}</span>
                </button>
              )}
            </>
          ) : loading ? (
            <span className="flex items-center gap-1.5">
              <Loader2 size={13} className="animate-spin" aria-hidden="true" />
              {t("chart.loading")}
            </span>
          ) : state.kind === "empty" || state.kind === "blocked" ? (
            <>
              <span>{state.text}</span>
              {state.kind === "empty" && state.action && (
                <button
                  type="button"
                  className="aq-btn h-[26px] px-3 text-[11px]"
                  onClick={state.action.onClick}
                  data-testid={state.action.testId}
                >
                  {state.action.label}
                </button>
              )}
            </>
          ) : (
            <span>{t("chart.noData")}</span>
          )}
        </div>
      </div>
    );
  } else if (tableOn) {
    const tbl = buildTable(tableSeries, xAxis.kind);
    body = (
      <div className={`${frameCls} overflow-auto`} data-testid={`${testId}-wrap`}>
        <table className="w-full text-[11px] border-collapse" data-testid={`${testId}-table`}>
          <caption className="sr-only">{label}</caption>
          <thead className="bg-surface-1 text-ink-muted sticky top-0">
            <tr>
              <th scope="col" className="px-2 py-1 text-right font-normal whitespace-nowrap">
                {xAxis.title}
              </th>
              {visibleWithData.map((s) => (
                <th key={s.id} scope="col" className="px-2 py-1 text-right font-normal whitespace-nowrap">
                  {s.label}
                </th>
              ))}
            </tr>
          </thead>
          <tbody>
            {tbl.x.map((xv, i) => (
              <tr key={i} className="border-t border-border">
                <td className="px-2 py-0.5 text-right font-mono tabular-nums whitespace-nowrap">
                  {formatX(xv, xAxis.kind, lang)}
                </td>
                {tbl.cols.map((col, j) => (
                  <td key={j} className="px-2 py-0.5 text-right font-mono tabular-nums whitespace-nowrap">
                    {col[i] === null ? "–" : formatValue(col[i] as number, yAxis, lang)}
                  </td>
                ))}
              </tr>
            ))}
          </tbody>
        </table>
      </div>
    );
  } else {
    body = (
      <div
        ref={wrapRef}
        className={`${frameCls} overflow-hidden ${panning ? "cursor-grabbing" : "cursor-crosshair"} touch-pan-y select-none`}
        tabIndex={0}
        role="group"
        aria-label={label}
        aria-describedby={descId}
        aria-busy={loading || undefined}
        onPointerMove={onPointerMove}
        onPointerDown={onPointerDown}
        onPointerUp={onPointerEnd}
        onPointerCancel={onPointerEnd}
        onPointerLeave={onPointerLeave}
        onClick={onClick}
        onDoubleClick={onDoubleClick}
        onKeyDown={onKeyDown}
        data-testid={`${testId}-wrap`}
        data-cursor={cursor ?? undefined}
        data-locked={locked ? "true" : "false"}
        data-zoomed={isZoomed ? "true" : "false"}
        data-x-domain={viewDomain ? `${viewDomain[0]},${viewDomain[1]}` : undefined}
        data-y-range={`${effectiveYAxis.range[0]},${effectiveYAxis.range[1]}`}
      >
        <canvas
          ref={baseRef}
          className={`absolute inset-0 w-full h-full block ${loading ? "opacity-40" : ""}`}
          role="img"
          aria-label={label}
          data-testid={testId}
        />
        <canvas
          ref={overRef}
          className="absolute inset-0 w-full h-full block pointer-events-none"
          aria-hidden="true"
          data-testid={`${testId}-cursor`}
        />
        {bubble}
        {!legend && canZoom && isZoomed && (
          <button
            type="button"
            className="aq-btn aq-btn-ghost absolute top-1.5 right-1.5 h-[24px] px-2 text-[11px] bg-surface-1/90 border border-border"
            onClick={(e) => {
              e.stopPropagation();
              resetZoom();
            }}
            data-testid={`${testId}-zoom-reset`}
          >
            {t("zoom.fullView")}
          </button>
        )}
        {loading && (
          <div className="absolute inset-0 flex items-center justify-center pointer-events-none">
            <span
              className="flex items-center gap-1.5 px-2.5 py-1 rounded-sm bg-surface-1 border border-border text-ink-muted text-[11px]"
              data-testid={`${testId}-state`}
              data-state="loading"
            >
              <Loader2 size={13} className="animate-spin" aria-hidden="true" />
              {t("chart.loading")}
            </span>
          </div>
        )}
      </div>
    );
  }

  return (
    <div className={`flex flex-col gap-1.5 ${className}`.trim()} data-testid={`${testId}-chart`}>
      {body}
      <span id={descId} className="sr-only">
        {description}
      </span>
      <span className="sr-only" role="status" aria-live="polite" data-testid={`${testId}-live`}>
        {statusText}
      </span>
      {legend && hasData && !stateBox && (
        <ChartLegend
          items={items}
          isHidden={isHidden}
          onToggle={(id) => toggleHidden(testId, id, series.find((s) => s.id === id)?.defaultHidden)}
          cursorText={cursorText}
          hint={
            (hintExtra ? `${hintExtra} · ` : "") +
            t(xAxis.kind === "logFreq" ? "chart.hintFreq" : "chart.hintTime") +
            " · " +
            t(locked ? "chart.locked" : "chart.clickToLock") +
            (canZoom ? " · " + t(wheelZoom === "plain" ? "zoom.hintPlain" : "zoom.hintCtrl") : "")
          }
          actions={actions}
          settings={
            isFreq && settingsOpen ? (
              <CursorSettings notation={notation} bandsOn={bandsOn} t={t} testId={testId} />
            ) : null
          }
          t={t}
          testId={testId}
        />
      )}
      {exportName && imageOpen && domain && (
        <ChartImageDialog
          open={imageOpen}
          onOpenChange={setImageOpen}
          source={imageSource}
          fileName={`${exportName}.png`}
          allowDbDecade={isFreq && !painter && yAxis.unit === "dB"}
          lang={lang}
          t={t}
          testId={testId}
        />
      )}
    </div>
  );
}
