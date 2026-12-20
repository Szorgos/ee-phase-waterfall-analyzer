import { useEffect, useId, useMemo, useRef, useState, type KeyboardEvent, type MouseEvent as ReactMouseEvent, type PointerEvent } from "react";
import { AlertTriangle, Loader2, RotateCcw } from "lucide-react";
import { translate } from "@/i18n";
import { triggerTextDownload } from "@/dsp/presets";
import { formatNote } from "@/dsp/musicNote";
import { paintChart } from "@/components/chart/bandStrip";
import { ChartImageDialog, type ChartImageSource } from "@/components/chart/ChartImageDialog";
import { CursorSettings } from "@/components/chart/CursorSettings";
import { PHONE_QUERY, useMediaQuery } from "@/utils/useMediaQuery";
import { useAppStore } from "@/store/appStore";
import { resolvePaint, SERIES_CAP, SERIES_COUNT, SERIES_DASH, SERIES_TOKENS, SERIES_WIDTH } from "@/theme/chartSeries";
import { ChartLegend, type LegendItem } from "@/components/chart/ChartLegend";
import { hiddenKey, resolveNotation, useChartPrefs } from "@/components/chart/chartPrefs";
import {
  CHART_PAN_STEP,
  CHART_ZOOM_FACTOR,
  freqTicksForView,
  panXRange,
  resetChartZoom,
  resolveChartZoom,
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
  freqTickLabel,
  freqTicks,
  niceTicks,
  stepCursor,
  tickLabel,
  valueAt,
  xDomain,
  type ChartSeries,
  type XAxisSpec,
  type YAxisSpec,
} from "@/components/chart/chartModel";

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
  };
}

/** A görbe színe a vásznon: a `paint` (csatornaszín, időskála), ha van, különben a pont sorszáma. */
export function seriesStroke(c: ChartColors, s: ChartSeries): string {
  const byIndex = c.series[((s.colorIndex % SERIES_COUNT) + SERIES_COUNT) % SERIES_COUNT]!;
  return s.paint ? resolvePaint(c.tokens ?? {}, s.colorIndex, s.paint, byIndex) : byIndex;
}

/** A rajzolt terület leképezése; a kurzorréteg ebből rajzol, így nem kell az egész grafikont újrarajzolni. */
export interface ChartLayout {
  plot: { l: number; t: number; w: number; h: number };
  xOf: (x: number) => number;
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
  yZoomed: boolean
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
    const xTicks = log
      ? xZoomed
        ? freqTicksForView(x0, x1, true)
        : freqTicks(x0, x1).map((f) => ({ value: f, label: freqTickLabel(f) }))
      : (() => {
          const nt = niceTicks(x0, x1, 8);
          return nt.ticks.map((xv) => ({ value: xv, label: tickLabel(xv, nt.step) }));
        })();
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
    const yt = yAxis.ticks ? { ticks: yAxis.ticks, step: 1 } : niceTicks(lo, hi, 6);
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
    for (const s of visible) {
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
      point: (_s, x, v) => {
        if (yZoomed && (v < lo || v > hi)) return null;
        return [xOf(x), yOf(v)];
      },
    };
  };
}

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
  legend = true,
  exportName,
  exportNote,
  imageTitle,
  wheelZoom = "ctrl",
  className = "",
}: {
  /** A vászon `data-testid`-je; a többi elem ebből képzett (`-wrap`, `-legend`, `-state` …). */
  testId: string;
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
}) {
  const lang = useAppStore((s) => s.lang);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const hiddenMap = useChartPrefs((s) => s.hidden);
  const toggleHidden = useChartPrefs((s) => s.toggleHidden);
  const tableOn = useChartPrefs((s) => s.table[testId] ?? false);
  const setTable = useChartPrefs((s) => s.setTable);
  const savedZoom = useChartPrefs((s) => s.zoom[testId]);
  const setZoom = useChartPrefs((s) => s.setZoom);
  const isHidden = (id: string) => series.length > 1 && !!hiddenMap[hiddenKey(testId, id)];
  const visible = series.filter((s) => !isHidden(s.id));

  const domain = useMemo(() => xDomain(xAxis, series), [xAxis, series]);
  // Saját rajzolónál (pl. vízesés / CSD) a nagyítás ki van kapcsolva (J3).
  const canZoom = !painter;
  const resolvedZoom = useMemo(
    () =>
      canZoom
        ? resolveChartZoom(domain, yAxis.range, savedZoom, xAxis.kind)
        : { x: null, y: null, isZoomed: false },
    // eslint-disable-next-line react-hooks/exhaustive-deps
    [canZoom, domain?.[0], domain?.[1], yAxis.range[0], yAxis.range[1], savedZoom, xAxis.kind]
  );
  const viewDomain = resolvedZoom.x ?? domain;
  const isZoomed = resolvedZoom.isZoomed;
  const effectiveYAxis: YAxisSpec = useMemo(
    () => (resolvedZoom.y ? { ...yAxis, range: resolvedZoom.y, ticks: undefined } : yAxis),
    [yAxis, resolvedZoom.y]
  );
  // J3 javítókör: szinkron frissülő nagyítási ref, hogy az egy képkockába eső görgő- és csippentésesemények
  // ne a legutóbbi render elavult állapotából számoljanak.
  const zoomRef = useRef<ChartZoomState>({ x: resolvedZoom.x, y: resolvedZoom.y });
  zoomRef.current = { x: resolvedZoom.x, y: resolvedZoom.y };
  const commitZoom = (next: ChartZoomState) => {
    zoomRef.current = next;
    setZoom(testId, next);
  };
  const resetZoom = () => commitZoom(resetChartZoom());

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
  const pinchRef = useRef<{ startDist: number; startX: [number, number] | null; startFrac: number } | null>(null);
  /** Az első ujj érintése előtti kurzor és rögzítés: ha 2. ujj érkezik (csippentés), ide áll vissza. */
  const preTouchCursorRef = useRef<{ ownCursor: number | null; cursor: number | null; locked: boolean } | null>(null);
  const [layoutGen, setLayoutGen] = useState(0);

  const paint =
    painter ?? xyPainter(xAxis, effectiveYAxis, markers, shadeBelow, resolvedZoom.x !== null, resolvedZoom.y !== null);
  const hiddenSig = series.map((s) => (isHidden(s.id) ? "0" : "1")).join("");

  // Alapréteg: rács, tengelyek, görbék. Adat-, nagyítás-, méret- és témaváltáskor rajzol újra.
  useEffect(() => {
    const wrap = wrapRef.current;
    const base = baseRef.current;
    const over = overRef.current;
    if (!showCanvas || !wrap || !base || !over || !viewDomain) return;
    const draw = () => {
      const rect = wrap.getBoundingClientRect();
      const w = Math.floor(rect.width);
      const h = Math.floor(rect.height);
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
      layoutRef.current = paintChart(paint, ctx, w, h, colors, visible, viewDomain, bandLabel);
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
    resolvedZoom.x !== null,
    resolvedZoom.y !== null,
  ]);

  // J3: nem passzív görgőfigyelő a vásznon, hogy nagyításkor a `preventDefault` valóban megállítsa az oldal görgetését.
  const wheelStateRef = useRef({
    canZoom,
    wheelZoom,
    domain,
    yRange: yAxis.range,
    axisKind: xAxis.kind,
    commitZoom,
  });
  wheelStateRef.current = {
    canZoom,
    wheelZoom,
    domain,
    yRange: yAxis.range,
    axisKind: xAxis.kind,
    commitZoom,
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
      const rect = wrap.getBoundingClientRect();
      const plot = layoutRef.current?.plot ?? {
        l: PAD.l,
        t: PAD.t,
        w: Math.max(1, rect.width - PAD.l - PAD.r),
        h: Math.max(1, rect.height - PAD.t - PAD.b),
      };
      const xFrac = Math.max(0, Math.min(1, (e.clientX - rect.left - plot.l) / Math.max(1, plot.w)));
      const yFracFromBottom = 1 - Math.max(0, Math.min(1, (e.clientY - rect.top - plot.t) / Math.max(1, plot.h)));
      const cur = zoomRef.current;

      if (e.ctrlKey && e.shiftKey) {
        e.preventDefault();
        const nextY = zoomYRange(s.yRange, cur.y, yFracFromBottom, factor);
        s.commitZoom({ x: cur.x, y: nextY });
        return;
      }
      if (e.ctrlKey) {
        e.preventDefault();
        const nextX = zoomXRange(s.domain, cur.x, xFrac, factor, s.axisKind);
        s.commitZoom({ x: nextX, y: cur.y });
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
      if (!e.altKey && !e.metaKey && s.wheelZoom === "plain") {
        e.preventDefault();
        const nextX = zoomXRange(s.domain, cur.x, xFrac, factor, s.axisKind);
        s.commitZoom({ x: nextX, y: cur.y });
      }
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
    for (const s of visible) {
      const v = valueAt(s, cursor, xAxis.kind);
      if (v === null) continue;
      const p = L.point(s, cursor, v);
      if (!p) continue;
      ctx.beginPath();
      ctx.arc(p[0], p[1], 3.5, 0, Math.PI * 2);
      ctx.fillStyle = seriesStroke(c, s);
      ctx.fill();
      ctx.lineWidth = 1.5;
      ctx.strokeStyle = c.bg;
      ctx.stroke();
    }
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [showCanvas, cursor, locked, layoutGen, viewDomain?.[0], viewDomain?.[1]]);

  const note = isFreq && cursorPrefs.noteOn && cursor !== null ? formatNote(cursor, cursorPrefs.tuningHz, notation) : "";
  const cursorText =
    cursor === null ? "" : t("chart.cursor", { x: formatX(cursor, xAxis.kind, lang) }) + (note ? ` · ${note}` : "");
  const items: LegendItem[] = series.map((s) => {
    const v = cursor === null ? null : valueAt(s, cursor, xAxis.kind);
    return {
      id: s.id,
      label: s.label,
      colorIndex: s.colorIndex,
      paint: s.paint,
      kind: s.kind,
      value: v === null ? null : formatValue(v, yAxis, lang),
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
    const rect = wrap.getBoundingClientRect();
    return L.invX(e.clientX - rect.left);
  };
  const onPointerMove = (e: PointerEvent<HTMLDivElement>) => {
    if (e.pointerType === "mouse") {
      if (locked) return;
      const x = xFromEvent(e);
      if (x !== null) setCursor(x);
      return;
    }
    if (!pointersRef.current.has(e.pointerId)) return;
    pointersRef.current.set(e.pointerId, { x: e.clientX, y: e.clientY });
    if (canZoom && domain && pointersRef.current.size >= 2 && pinchRef.current) {
      const pts = [...pointersRef.current.values()];
      const p1 = pts[0]!;
      const p2 = pts[1]!;
      const dist = Math.hypot(p2.x - p1.x, p2.y - p1.y);
      if (pinchRef.current.startDist > 4 && dist > 4) {
        // A csippentés mindig a kezdeti távolsághoz és tartományhoz képest számol (egy képkockában több move esetén is pontos).
        const factor = dist / pinchRef.current.startDist;
        const nextX = zoomXRange(domain, pinchRef.current.startX, pinchRef.current.startFrac, factor, xAxis.kind);
        commitZoom({ x: nextX, y: zoomRef.current.y });
      }
      return;
    }
    if (!draggingRef.current) return;
    const x = xFromEvent(e);
    if (x !== null) setCursor(x);
  };
  const onPointerDown = (e: PointerEvent<HTMLDivElement>) => {
    if (e.pointerType === "mouse") return;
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
      let startFrac = 0.5;
      const wrap = wrapRef.current;
      if (wrap) {
        const rect = wrap.getBoundingClientRect();
        const plot = layoutRef.current?.plot ?? {
          l: PAD.l,
          t: PAD.t,
          w: Math.max(1, rect.width - PAD.l - PAD.r),
          h: Math.max(1, rect.height - PAD.t - PAD.b),
        };
        startFrac = Math.max(0, Math.min(1, (midX - rect.left - plot.l) / Math.max(1, plot.w)));
      }
      pinchRef.current = { startDist, startX: zoomRef.current.x, startFrac };
      return;
    }
    if (pointersRef.current.size === 1) {
      preTouchCursorRef.current = { ownCursor, cursor, locked };
      draggingRef.current = true;
      const x = xFromEvent(e);
      if (x !== null) setCursor(x);
      setLocked(true);
    }
  };
  const onPointerEnd = (e: PointerEvent<HTMLDivElement>) => {
    pointersRef.current.delete(e.pointerId);
    if (pointersRef.current.size < 2) pinchRef.current = null;
    if (pointersRef.current.size === 0) {
      draggingRef.current = false;
      preTouchCursorRef.current = null;
    }
  };
  const onClick = (e: ReactMouseEvent<HTMLDivElement>) => {
    const pt = (e.nativeEvent as Partial<globalThis.PointerEvent>).pointerType;
    if (pt && pt !== "mouse") return;
    const L = layoutRef.current;
    const wrap = wrapRef.current;
    setLocked(!locked);
    if (L && wrap) setCursor(L.invX(e.clientX - wrap.getBoundingClientRect().left));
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
  const doExport = () => {
    if (!exportName) return;
    triggerTextDownload(`${exportName}.txt`, buildExportText(visibleWithData, xAxis.kind, xAxis.title, yAxis.title, exportNote));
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
    const tbl = buildTable(visibleWithData, xAxis.kind);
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
        className={`${frameCls} overflow-hidden cursor-crosshair touch-pan-y select-none`}
        tabIndex={0}
        role="group"
        aria-label={label}
        aria-describedby={descId}
        aria-busy={loading || undefined}
        onPointerMove={onPointerMove}
        onPointerDown={onPointerDown}
        onPointerUp={onPointerEnd}
        onPointerCancel={onPointerEnd}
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
          onToggle={(id) => toggleHidden(testId, id)}
          cursorText={cursorText}
          hint={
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
