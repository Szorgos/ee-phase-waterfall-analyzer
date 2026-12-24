import { useCallback, useEffect, useMemo, useRef, useState, type KeyboardEvent, type MouseEvent, type PointerEvent } from "react";
import type { AnalysisCsdResult, AnalysisEtcResult, AnalysisStepResult } from "@/ws/protocol";
import {
  applyStroke,
  chartInnerBox,
  drawAxisTitles,
  MeasureChart,
  PAD,
  type ChartPainter,
  type ChartState,
  type ChartWheelZoom,
} from "@/components/chart/MeasureChart";
import { formatMs, formatValue, freqTickLabel, freqTicks, niceTicks, tickLabel, type ChartSeries, type YAxisSpec } from "@/components/chart/chartModel";
import { drawHeatScale, HEAT_SCALE_W } from "@/components/chart/heatParts";
import { nearestIndex } from "@/dsp/noiseRing";
import { CSD_TIME_RAMP } from "@/theme/chartSeries";
import { heatColors, type HeatScale } from "@/theme/heatRamp";

type T = (key: string, vars?: Record<string, string | number>) => string;

/** Közös adatok az elemzés grafikonjaihoz (F2: a rajzolók a közös `MeasureChart`-ra költöztek). */
interface PlotBase {
  /** A grafikon neve (képernyőolvasó). */
  label: string;
  /** A görbe neve a jelmagyarázatban: „#1 · bal · ETC”. */
  seriesLabel: string;
  /** A mérési pont sorszáma (0-tól): ebből jön a `--series-N` szín. */
  colorIndex: number;
  state?: ChartState;
  exportName?: string;
  /** A kép rövid címe (a `label` a képernyőolvasónak szóló hosszabb leírás). */
  imageTitle?: string;
  /** F3: a grafikon magassága és a gyökér osztályai (a Mérés nézetben kitölti a színpadot) */
  heightClass?: string;
  className?: string;
  /** J3: görgős nagyítási mód (alap: „ctrl”). */
  wheelZoom?: ChartWheelZoom;
  t: T;
}

function timeSeries(id: string, label: string, colorIndex: number, t0: number, dt: number, v: ReadonlyArray<number | null>) {
  return { id, label, colorIndex, kind: "measured" as const, x: v.map((_, i) => t0 + i * dt), y: v };
}

/** Energia-idő görbe (ETC): dB az idő függvényében, a kiemelt csúcsok jelölve. */
export function EtcPlot({ result, label, seriesLabel, colorIndex, state, exportName, imageTitle, heightClass, className, wheelZoom, t }: PlotBase & { result: AnalysisEtcResult | null }) {
  const series = useMemo<ChartSeries[]>(
    () => (result ? [timeSeries("etc", seriesLabel, colorIndex, result.t0_ms, result.dt_ms, result.db)] : []),
    [result, seriesLabel, colorIndex]
  );
  const markers = useMemo(() => (result ? result.peaks.map((p) => ({ x: p.t_ms, y: p.db })) : undefined), [result]);
  return (
    <MeasureChart
      testId="room-etc-canvas"
      label={label}
      xAxis={{ kind: "linTime", title: t("chart.axis.time") }}
      yAxis={{ title: t("chart.axis.level"), unit: "dB", range: [-80, 0], decimals: 1 }}
      series={series}
      markers={markers}
      state={state}
      exportName={exportName}
      imageTitle={imageTitle}
      heightClass={heightClass}
      className={className}
      wheelZoom={wheelZoom}
    />
  );
}

/** Lépésválasz: a normált érték (±1) az idő függvényében. */
export function StepPlot({ result, label, seriesLabel, colorIndex, state, exportName, imageTitle, heightClass, className, wheelZoom, t }: PlotBase & { result: AnalysisStepResult | null }) {
  const series = useMemo<ChartSeries[]>(
    () => (result ? [timeSeries("step", seriesLabel, colorIndex, result.t0_ms, result.dt_ms, result.v)] : []),
    [result, seriesLabel, colorIndex]
  );
  return (
    <MeasureChart
      testId="room-step-canvas"
      label={label}
      xAxis={{ kind: "linTime", title: t("chart.axis.time") }}
      yAxis={{ title: t("chart.axis.step"), unit: "", range: [-1.1, 1.1], ticks: [1, 0.5, 0, -0.5, -1], decimals: 3, signed: true }}
      series={series}
      state={state}
      exportName={exportName}
      imageTitle={imageTitle}
      heightClass={heightClass}
      className={className}
      wheelZoom={wheelZoom}
    />
  );
}

/**
 * R3a: log-frekvenciás grafikon több görbével (fázis, csoportkésleltetés, FDW). `yAxis.range` a függőleges
 * tartomány, `yAxis.ticks` rögzített rács (pl. ±180°); a burkolt fázis görbéi `wrap: true`-val jönnek (a ±180°-os
 * átugrásnál nincs függőleges vonal). Csak a motor `analysis_result` tömbjeiből rajzol.
 */
export function FreqPlot({
  series,
  yAxis,
  label,
  testId,
  state,
  exportName,
  exportNote,
  imageTitle,
  shadeBelow,
  cursor,
  onCursorChange,
  heightClass,
  className,
  wheelZoom,
  t,
}: {
  series: ChartSeries[];
  yAxis: YAxisSpec;
  label: string;
  testId: string;
  state?: ChartState;
  exportName?: string;
  exportNote?: string;
  imageTitle?: string;
  shadeBelow?: number;
  cursor?: number | null;
  onCursorChange?: (x: number) => void;
  heightClass?: string;
  className?: string;
  wheelZoom?: ChartWheelZoom;
  t: T;
}) {
  return (
    <MeasureChart
      testId={testId}
      label={label}
      xAxis={{ kind: "logFreq", title: t("chart.axis.freq") }}
      yAxis={yAxis}
      series={series}
      state={state}
      exportName={exportName}
      exportNote={exportNote}
      imageTitle={imageTitle}
      shadeBelow={shadeBelow}
      cursor={cursor}
      onCursorChange={onCursorChange}
      heightClass={heightClass}
      className={className}
      wheelZoom={wheelZoom}
    />
  );
}

const CSD_RANGE_DB = 60;

function fmtMs(v: number): string {
  return Math.abs(v) >= 100 ? String(Math.round(v)) : String(Math.round(v * 10) / 10);
}

/** A vízesés mélysége a rajzterület arányában (B4, 2026-12-18: a szeletek jól szétváljanak). */
export const CSD_DEPTH_X = 0.28;
export const CSD_DEPTH_Y = 0.3;

/**
 * A szelet eltolása a mélységben (0 = elöl, lent, balra; 1 = hátul, fent, jobbra). Az idő a néző felé jön: a 0 ms-os
 * szelet hátul van, a későbbiek előre és lefelé lépnek, így a halkuló szeletek nem takarják el egymást (B4).
 */
export function csdDepth(s: number, slices: number): number {
  return slices > 1 ? (slices - 1 - s) / (slices - 1) : 0;
}

/** Az időfeliratok helye a kép jobb, ferde élén; szint szerinti színnél mellette a skála. */
const CSD_TIME_W = 34;
/** Szint szerinti színnél két vékony szeletvonal közt legalább ennyi képpont van, különben a felület besötétedne. */
const CSD_LINE_GAP_PX = 5;

/** A kép leképezése: `s` a szelet sorszáma. */
export interface CsdGeometry {
  xOf: (f: number, s: number) => number;
  freqAt: (px: number, s: number) => number;
  baseY: (s: number) => number;
  yOf: (db: number, s: number) => number;
}

/** A mutató alatti szelet és frekvencia: a legelöl lévő felület, amelyik a képpontot takarja; ha nincs ilyen, a legközelebbi. */
export function csdHit(g: CsdGeometry, f: readonly number[], db: ReadonlyArray<ReadonlyArray<number | null>>, px: number, py: number): { slice: number; hz: number } {
  let near = { slice: 0, hz: f[0]!, d: Infinity };
  for (let s = db.length - 1; s >= 0; s--) {
    const hz = Math.max(f[0]!, Math.min(f[f.length - 1]!, g.freqAt(px, s)));
    const v = db[s]![nearestIndex(f, hz, true)];
    const y = g.yOf(typeof v === "number" ? v : -CSD_RANGE_DB, s);
    const inside = Math.abs(g.xOf(hz, s) - px) < 1;
    if (inside && py >= y && py <= g.baseY(s)) return { slice: s, hz };
    const d = Math.abs(py - y) + (inside ? 0 : 1000);
    if (d < near.d) near = { slice: s, hz, d };
  }
  return { slice: near.slice, hz: near.hz };
}

/**
 * Vízesés (CSD): az idő a néző felé jön (`csdDepth`); a rajzolás a 0 ms-os, hátsó szelettel kezdődik, és a legkésőbbi,
 * első szelettel végződik; minden szelet kitöltése takarja a mögötte lévőket. `colorBy` „level”: a kitöltés színe a szint,
 * a spektrogrammal közös skálán, így a sűrű szeletek összefüggő felületnek látszanak. „time” (alap): háttérszínű kitöltés, a
 * vonal színe az idő (`CSD_TIME_RAMP`: sárga → piros → kék, R20-kivétel, 2026-12-18). A függőleges skála `CSD_RANGE_DB` dB.
 * A kurzor frekvenciát, időt és szintet mond: egérrel a mutató alatti felület pontja, billentyűzettel ← → frekvencia,
 * ↑ ↓ idő. A three.js-es élő vízesés külön marad; ez a mért IR statikus képe.
 */
export function CsdPlot({
  result,
  label,
  seriesLabel,
  colorIndex,
  colorBy = "time",
  scale = "multi",
  lang = "hu",
  state,
  exportName,
  imageTitle,
  heightClass = "h-[260px]",
  className,
  t,
}: PlotBase & { result: AnalysisCsdResult | null; colorBy?: "level" | "time"; scale?: HeatScale; lang?: string }) {
  const level = colorBy === "level";
  const series = useMemo<ChartSeries[]>(() => {
    if (!result) return [];
    const n = result.db.length;
    return result.db.map((row, s) => ({
      id: `s${s}`,
      label: `${seriesLabel} · ${fmtMs(result.t_ms[s] ?? 0)} ms`,
      colorIndex,
      ...(level ? {} : { paint: { ramp: CSD_TIME_RAMP, t: n > 1 ? s / (n - 1) : 0 } }),
      kind: "measured" as const,
      x: result.f,
      y: row,
    }));
  }, [result, seriesLabel, colorIndex, level]);

  // A kurzor szelete. A mutató helyét a grafikon kezelője előtt jegyezzük fel (capture), így a leképezés már ismeri
  const [slice, setSlice] = useState(0);
  const sliceRef = useRef(0);
  const pointerY = useRef<number | null>(null);
  const boxRef = useRef<HTMLDivElement | null>(null);
  useEffect(() => {
    sliceRef.current = 0;
    setSlice(0);
  }, [result]);
  const notePointer = (e: PointerEvent<HTMLDivElement> | MouseEvent<HTMLDivElement>) => {
    const wrap = boxRef.current?.querySelector<HTMLElement>('[data-testid="room-csd-canvas-wrap"]');
    pointerY.current = wrap && wrap.contains(e.target as Node) ? e.clientY - chartInnerBox(wrap).top : null;
  };
  const onKeyDown = (e: KeyboardEvent<HTMLDivElement>) => {
    if (!result || (e.key !== "ArrowUp" && e.key !== "ArrowDown")) return;
    if (!(e.target as HTMLElement).matches('[data-testid="room-csd-canvas-wrap"]')) return;
    e.preventDefault();
    // felfelé hátrébb, a korábbi időhöz
    const next = sliceRef.current + (e.key === "ArrowUp" ? -1 : 1) * (e.shiftKey ? 10 : 1);
    sliceRef.current = Math.max(0, Math.min(result.db.length - 1, next));
    setSlice(sliceRef.current);
  };

  const yTitle = t("chart.axis.level");
  const xTitle = t("chart.axis.freq");
  const zTitle = t("chart.axis.time");
  const painter = useCallback<ChartPainter>(
    (ctx, w, h, c, visible) => {
      if (!result) return null;
      const slices = result.db.length;
      const nf = result.f.length;
      if (slices < 1 || nf < 2) return null;
      const f0 = result.f[0]!;
      const f1 = result.f[nf - 1]!;
      const fLo = Math.log10(f0);
      const fSpan = Math.max(1e-9, Math.log10(f1) - fLo);
      const rightPad = CSD_TIME_W + (level ? HEAT_SCALE_W : 0);
      const depthX = (w - PAD.l - PAD.r) * CSD_DEPTH_X;
      const depthY = (h - PAD.t - PAD.b) * CSD_DEPTH_Y;
      const plotW = w - PAD.l - rightPad - depthX;
      const amp = (h - PAD.t - PAD.b - depthY) * 0.9;
      const sFront = slices - 1;
      const g: CsdGeometry = {
        xOf: (f, s) => PAD.l + ((Math.log10(f) - fLo) / fSpan) * plotW + csdDepth(s, slices) * depthX,
        freqAt: (px, s) => Math.pow(10, fLo + ((px - PAD.l - csdDepth(s, slices) * depthX) / plotW) * fSpan),
        baseY: (s) => h - PAD.b - csdDepth(s, slices) * depthY,
        yOf: (db, s) => h - PAD.b - csdDepth(s, slices) * depthY - ((Math.max(-CSD_RANGE_DB, Math.min(0, db)) + CSD_RANGE_DB) / CSD_RANGE_DB) * amp,
      };
      const { xOf, yOf, baseY } = g;
      const sliceOf = (id: string) => Number(id.slice(1));
      const line = (x0: number, y0: number, x1: number, y1: number) => {
        ctx.beginPath();
        ctx.moveTo(x0, y0);
        ctx.lineTo(x1, y1);
        ctx.stroke();
      };

      // frekvencia-rács az alapsíkon: a legelső (legkésőbbi) szelettől ferdén hátra a 0 ms-os szeletig
      ctx.font = "10px monospace";
      ctx.lineWidth = 1;
      ctx.setLineDash([]);
      ctx.strokeStyle = c.grid;
      ctx.fillStyle = c.text;
      ctx.textAlign = "center";
      ctx.textBaseline = "top";
      for (const f of freqTicks(f0, f1)) {
        line(Math.round(xOf(f, sFront)) + 0.5, baseY(sFront), xOf(f, 0), baseY(0));
        ctx.fillText(freqTickLabel(f), xOf(f, sFront), h - PAD.b + 4);
      }
      // szintskála: a legelső szelet éle balra, a hátsó falon vízszintes vonalak
      ctx.textAlign = "right";
      ctx.textBaseline = "middle";
      for (const db of [0, -20, -40, -60]) {
        line(PAD.l, Math.round(yOf(db, sFront)) + 0.5, xOf(f0, 0), yOf(db, 0));
        line(xOf(f0, 0), yOf(db, 0), xOf(f1, 0), yOf(db, 0));
        ctx.fillText(String(db), PAD.l - 5, Math.round(yOf(db, sFront)) + 0.5);
      }
      drawAxisTitles(ctx, c, w, h, xTitle, yTitle);

      // A rajzolás sorrendje az idő: a 0 ms-os (hátsó) szelet először, a legkésőbbi (elülső) utoljára.
      const shown = new Set(visible.map((s) => s.id));
      const lut = level ? heatColors(scale, c, 24) : [];
      const every = Math.max(1, Math.ceil(CSD_LINE_GAP_PX / Math.max(0.1, depthY / Math.max(1, sFront))));
      for (let s = 0; s < slices; s++) {
        const ser = series[s];
        if (!ser || !shown.has(ser.id)) continue;
        const row = result.db[s]!;
        const pts: Array<[number, number]> = [];
        for (let i = 0; i < nf; i++) {
          const v = row[i];
          pts.push([xOf(result.f[i]!, s), yOf(typeof v === "number" && Number.isFinite(v) ? v : -CSD_RANGE_DB, s)]);
        }
        ctx.globalAlpha = 1;
        ctx.beginPath();
        ctx.moveTo(pts[0]![0], baseY(s));
        for (const [x, y] of pts) ctx.lineTo(x, y);
        ctx.lineTo(pts[nf - 1]![0], baseY(s));
        ctx.closePath();
        if (level) {
          // Egy szeleten belül a magasság a szint, ezért a szint színe egy függőleges színátmenet
          const grad = ctx.createLinearGradient(0, baseY(s), 0, baseY(s) - amp);
          lut.forEach((color, i) => grad?.addColorStop(i / (lut.length - 1), color));
          ctx.fillStyle = grad;
        } else ctx.fillStyle = c.bg;
        ctx.fill();
        if (level) {
          if ((sFront - s) % every !== 0) continue;
          ctx.strokeStyle = lut[0]!;
          ctx.lineWidth = 0.75;
          ctx.setLineDash([]);
          ctx.globalAlpha = 0.55;
        } else {
          applyStroke(ctx, c, ser);
          if (s !== 0) ctx.lineWidth = 1.25;
        }
        ctx.beginPath();
        pts.forEach(([x, y], i) => (i === 0 ? ctx.moveTo(x, y) : ctx.lineTo(x, y)));
        ctx.stroke();
      }
      ctx.globalAlpha = 1;

      // időtengely a jobb, ferde élen: a 0 ms hátul, fent; a vég elöl, lent
      const t0 = result.t_ms[0] ?? 0;
      const t1 = result.t_ms[sFront] ?? 0;
      const edge = (ms: number): [number, number] => {
        const d = t1 > t0 ? 1 - (ms - t0) / (t1 - t0) : 0;
        return [PAD.l + plotW + d * depthX, h - PAD.b - d * depthY];
      };
      ctx.setLineDash([]);
      ctx.lineWidth = 1;
      ctx.strokeStyle = c.text;
      ctx.fillStyle = c.text;
      ctx.font = "10px monospace";
      ctx.textAlign = "left";
      ctx.textBaseline = "middle";
      line(...edge(t0), ...edge(t1));
      const tt = niceTicks(t0, t1, Math.max(2, Math.floor(depthY / 24)));
      for (const ms of tt.ticks) {
        const [x, y] = edge(ms);
        line(x, y, x + 4, y);
        ctx.fillText(tickLabel(ms, tt.step), x + 7, y);
      }
      ctx.save();
      const [mx, my] = edge((t0 + t1) / 2);
      ctx.translate(mx + 14, my + 20);
      ctx.rotate(-Math.atan2(depthY, depthX));
      ctx.font = "11px Inter, system-ui, sans-serif";
      ctx.textAlign = "center";
      ctx.fillText(zTitle, 0, 6);
      ctx.restore();
      if (level) drawHeatScale(ctx, lut, c, w - HEAT_SCALE_W + 14, PAD.t + 14, h - PAD.t - PAD.b - 14);

      const plot = { l: PAD.l, t: PAD.t, w: plotW + depthX, h: h - PAD.t - PAD.b };
      return {
        plot,
        xOf: (f: number) => xOf(f, Math.min(sliceRef.current, sFront)),
        // a sávnevek a kép fölött, a hátsó (0 ms-os) szelet fölött állnak, a kurzortól függetlenül
        stripX: (f: number) => xOf(f, 0),
        invX: (px: number) => {
          const py = pointerY.current;
          if (py === null) return Math.max(f0, Math.min(f1, g.freqAt(px, Math.min(sliceRef.current, sFront))));
          const hit = csdHit(g, result.f, result.db, px, py);
          sliceRef.current = hit.slice;
          return hit.hz;
        },
        // csak a kurzor szeletén van pont: 120 szelet pontjai összefüggő csíkká folynának
        point: (ser, f, v) => {
          const s = sliceOf(ser.id);
          return s === Math.min(sliceRef.current, sFront) ? [xOf(f, s), yOf(v, s)] : null;
        },
      };
    },
    [result, series, level, scale, xTitle, yTitle, zTitle]
  );

  const at = result ? Math.min(slice, result.db.length - 1) : 0;
  const cursorStatus = (hz: number): string | null => {
    if (!result) return null;
    const v = result.db[at]?.[nearestIndex(result.f, hz, true)];
    const ms = formatMs(result.t_ms[at] ?? 0, lang).replace("-", "−");
    return `${ms} · ${typeof v === "number" ? formatValue(v, { unit: "dB", decimals: 1 }, lang) : "–"}`;
  };

  return (
    <div ref={boxRef} className="contents" onPointerMoveCapture={notePointer} onPointerDownCapture={notePointer} onClickCapture={notePointer} onKeyDown={onKeyDown}>
      <MeasureChart
        testId="room-csd-canvas"
        label={label}
        xAxis={{ kind: "logFreq", title: xTitle }}
        yAxis={{ title: yTitle, unit: "dB", range: [-CSD_RANGE_DB, 0], decimals: 1 }}
        series={series}
        painter={painter}
        legendList={!level}
        cursorKey={slice}
        hintExtra={t("csd.hint")}
        cursorStatus={cursorStatus}
        onCursorChange={() => setSlice(sliceRef.current)}
        state={state}
        exportName={exportName}
        imageTitle={imageTitle}
        heightClass={heightClass}
        className={className}
      />
    </div>
  );
}
