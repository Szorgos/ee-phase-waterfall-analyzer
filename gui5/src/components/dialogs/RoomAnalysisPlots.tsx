import { useCallback, useMemo } from "react";
import type { AnalysisCsdResult, AnalysisEtcResult, AnalysisStepResult } from "@/ws/protocol";
import {
  applyStroke,
  drawAxisTitles,
  MeasureChart,
  PAD,
  type ChartPainter,
  type ChartState,
  type ChartWheelZoom,
} from "@/components/chart/MeasureChart";
import { freqTickLabel, freqTicks, type ChartSeries, type YAxisSpec } from "@/components/chart/chartModel";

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
      yAxis={{ title: t("chart.axis.level"), unit: "dB", range: [-80, 0], ticks: [0, -20, -40, -60, -80], decimals: 1 }}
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

/**
 * Vízesés (CSD): a szeletek hátulról előre, egymás mögött eltolva, a vonal alatt kitöltve (rejtett vonal elhagyása);
 * a függőleges skála `CSD_RANGE_DB` dB. Szeletenként egy görbe a jelmagyarázatban (a kurzor minden szeleten jelöl).
 * A three.js-es élő vízesés külön marad; ez a mért IR statikus képe.
 */
export function CsdPlot({ result, label, seriesLabel, colorIndex, state, exportName, imageTitle, heightClass = "h-[260px]", className, t }: PlotBase & { result: AnalysisCsdResult | null }) {
  const series = useMemo<ChartSeries[]>(() => {
    if (!result) return [];
    const n = result.db.length;
    return result.db.map((row, s) => ({
      id: `s${s}`,
      label: `${seriesLabel} · ${fmtMs(result.t_ms[s] ?? 0)} ms`,
      colorIndex,
      kind: "measured" as const,
      x: result.f,
      y: row,
      alpha: s === 0 ? 1 : 0.35 + 0.55 * (1 - s / Math.max(1, n - 1)),
    }));
  }, [result, seriesLabel, colorIndex]);

  const yTitle = t("chart.axis.level");
  const xTitle = t("chart.axis.freq");
  const painter = useCallback<ChartPainter>(
    (ctx, w, h, c, visible) => {
      if (!result) return null;
      const slices = result.db.length;
      const nf = result.f.length;
      if (slices < 1 || nf < 2) return null;
      const fLo = Math.log10(result.f[0]!);
      const fHi = Math.log10(result.f[nf - 1]!);
      const depthX = Math.min(60, (w - PAD.l - PAD.r) * 0.18);
      const depthY = Math.min(70, (h - PAD.t - PAD.b) * 0.4);
      const plotW = w - PAD.l - PAD.r - depthX;
      const baseH = h - PAD.t - PAD.b - depthY;
      const amp = baseH * 0.9;
      const xOf = (f: number, s: number) =>
        PAD.l + ((Math.log10(f) - fLo) / Math.max(1e-9, fHi - fLo)) * plotW + (slices > 1 ? (s / (slices - 1)) * depthX : 0);
      const baseY = (s: number) => h - PAD.b - (slices > 1 ? (s / (slices - 1)) * depthY : 0);
      const yOf = (db: number, s: number) =>
        baseY(s) - ((Math.max(-CSD_RANGE_DB, Math.min(0, db)) + CSD_RANGE_DB) / CSD_RANGE_DB) * amp;
      const sliceOf = (id: string) => Number(id.slice(1));

      // frekvencia-rács az első (legközelebbi) szelet alján, ferdén hátra
      ctx.font = "10px monospace";
      ctx.textAlign = "center";
      ctx.textBaseline = "top";
      for (const f of freqTicks(result.f[0]!, result.f[nf - 1]!)) {
        const x = Math.round(xOf(f, 0)) + 0.5;
        ctx.strokeStyle = c.grid;
        ctx.lineWidth = 1;
        ctx.setLineDash([]);
        ctx.beginPath();
        ctx.moveTo(x, baseY(0));
        ctx.lineTo(xOf(f, slices - 1), baseY(slices - 1));
        ctx.stroke();
        ctx.fillStyle = c.text;
        ctx.fillText(freqTickLabel(f), x, h - PAD.b + 4);
      }
      // szintskála az első szelethez (0 … −60 dB)
      ctx.textAlign = "right";
      ctx.textBaseline = "middle";
      for (const db of [0, -20, -40, -60]) {
        const y = Math.round(yOf(db, 0)) + 0.5;
        ctx.fillStyle = c.text;
        ctx.fillText(String(db), PAD.l - 5, y);
      }
      drawAxisTitles(ctx, c, w, h, xTitle, yTitle);

      const shown = new Set(visible.map((s) => s.id));
      for (let s = slices - 1; s >= 0; s--) {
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
        ctx.fillStyle = c.bg;
        ctx.fill();
        applyStroke(ctx, c, ser);
        if (s !== 0) ctx.lineWidth = 1;
        ctx.beginPath();
        pts.forEach(([x, y], i) => (i === 0 ? ctx.moveTo(x, y) : ctx.lineTo(x, y)));
        ctx.stroke();
      }
      ctx.globalAlpha = 1;

      // idő-felirat az első és az utolsó szeletnél (jobb szél)
      ctx.textAlign = "left";
      ctx.textBaseline = "middle";
      ctx.fillStyle = c.text;
      ctx.font = "10px monospace";
      const sLast = slices - 1;
      ctx.fillText(`${fmtMs(result.t_ms[0] ?? 0)} ms`, Math.min(w - 44, xOf(result.f[nf - 1]!, 0) + 3), baseY(0) - 4);
      if (sLast > 0) {
        ctx.fillText(`${fmtMs(result.t_ms[sLast] ?? 0)} ms`, Math.min(w - 44, xOf(result.f[nf - 1]!, sLast) + 3), baseY(sLast) - 4);
      }

      const plot = { l: PAD.l, t: PAD.t, w: plotW + depthX, h: h - PAD.t - PAD.b };
      return {
        plot,
        xOf: (f: number) => xOf(f, 0),
        invX: (px: number) => {
          const u = fLo + ((px - PAD.l) / plotW) * (fHi - fLo);
          return Math.max(result.f[0]!, Math.min(result.f[nf - 1]!, Math.pow(10, u)));
        },
        point: (ser, f, v) => {
          const s = sliceOf(ser.id);
          return Number.isFinite(s) ? [xOf(f, s), yOf(v, s)] : null;
        },
      };
    },
    [result, series, xTitle, yTitle]
  );

  return (
    <MeasureChart
      testId="room-csd-canvas"
      label={label}
      xAxis={{ kind: "logFreq", title: xTitle }}
      yAxis={{ title: yTitle, unit: "dB", range: [-CSD_RANGE_DB, 0], decimals: 1 }}
      series={series}
      painter={painter}
      state={state}
      exportName={exportName}
      imageTitle={imageTitle}
      heightClass={heightClass}
      className={className}
    />
  );
}
