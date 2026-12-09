import { useEffect, useRef } from "react";
import type { AnalysisCsdResult, AnalysisEtcResult, AnalysisStepResult } from "@/ws/protocol";

/** A témából (CSS-tokenek) olvasott rajzszínek; a vászon így sötét és világos témában is olvasható. */
interface PlotColors {
  bg: string;
  grid: string;
  text: string;
  line: string;
  strong: string;
  mark: string;
}

function readColors(): PlotColors {
  const s = getComputedStyle(document.documentElement);
  const v = (name: string, fb: string) => s.getPropertyValue(name).trim() || fb;
  return {
    bg: v("--surface-0", "#0c0f13"),
    grid: v("--border", "#2a3340"),
    text: v("--ink-subtle", "#8b98ab"),
    line: v("--accent-text", "#7cb0ff"),
    strong: v("--ink", "#edf1f6"),
    mark: v("--warn-text", "#fbbf24"),
  };
}

type Painter = (ctx: CanvasRenderingContext2D, w: number, h: number, c: PlotColors) => void;

/**
 * Közös vászonkeret: méretezés (ResizeObserver, DPR ≤ 2) és témaszínek. Kizárólag a motor `analysis_result`
 * tömbjeiből rajzol; a rajzoló függvény a `deps` változásakor fut újra. Rejtett vászon nem rajzol (R5).
 */
function PlotCanvas({
  paint,
  deps,
  label,
  testId,
  heightClass = "h-[200px]",
}: {
  paint: Painter;
  deps: readonly unknown[];
  label: string;
  testId: string;
  heightClass?: string;
}) {
  const wrapRef = useRef<HTMLDivElement | null>(null);
  const canvasRef = useRef<HTMLCanvasElement | null>(null);

  useEffect(() => {
    const wrap = wrapRef.current;
    const canvas = canvasRef.current;
    if (!wrap || !canvas) return;
    const draw = () => {
      const rect = wrap.getBoundingClientRect();
      const w = Math.floor(rect.width);
      const h = Math.floor(rect.height);
      if (w < 40 || h < 40) return;
      const dpr = Math.min(2, window.devicePixelRatio || 1);
      if (canvas.width !== Math.round(w * dpr) || canvas.height !== Math.round(h * dpr)) {
        canvas.width = Math.round(w * dpr);
        canvas.height = Math.round(h * dpr);
      }
      const ctx = canvas.getContext("2d");
      if (!ctx) return;
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      const colors = readColors();
      ctx.fillStyle = colors.bg;
      ctx.fillRect(0, 0, w, h);
      paint(ctx, w, h, colors);
    };
    draw();
    const ro = new ResizeObserver(draw);
    ro.observe(wrap);
    // Témaváltás: a `data-theme` attribútum változására újrarajzolunk.
    const mo = new MutationObserver(draw);
    mo.observe(document.documentElement, { attributes: true });
    return () => {
      ro.disconnect();
      mo.disconnect();
    };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, deps);

  return (
    <div
      ref={wrapRef}
      className={`w-full ${heightClass} rounded-sm border border-border overflow-hidden bg-surface-0`}
      data-testid={`${testId}-wrap`}
    >
      <canvas ref={canvasRef} className="w-full h-full block" role="img" aria-label={label} data-testid={testId} />
    </div>
  );
}

const PAD = { l: 38, r: 12, t: 10, b: 22 } as const;

function fmtMs(v: number): string {
  return Math.abs(v) >= 100 ? String(Math.round(v)) : String(Math.round(v * 10) / 10);
}

/** Idő-tengely rácsa és felirata; a lépés 1-2-5 sorozatból, legfeljebb ~8 vonal. */
function drawTimeAxis(
  ctx: CanvasRenderingContext2D,
  c: PlotColors,
  w: number,
  h: number,
  t0: number,
  t1: number
): (t: number) => number {
  const plotW = w - PAD.l - PAD.r;
  const xOf = (t: number) => PAD.l + ((t - t0) / Math.max(1e-9, t1 - t0)) * plotW;
  const raw = (t1 - t0) / 8;
  const mag = Math.pow(10, Math.floor(Math.log10(Math.max(raw, 1e-6))));
  const step = [1, 2, 5, 10].map((m) => m * mag).find((s) => s >= raw) ?? raw;
  ctx.font = "10px monospace";
  ctx.textAlign = "center";
  ctx.textBaseline = "top";
  ctx.lineWidth = 1;
  for (let t = Math.ceil(t0 / step) * step; t <= t1 + 1e-9; t += step) {
    const x = Math.round(xOf(t)) + 0.5;
    ctx.strokeStyle = c.grid;
    ctx.beginPath();
    ctx.moveTo(x, PAD.t);
    ctx.lineTo(x, h - PAD.b);
    ctx.stroke();
    ctx.fillStyle = c.text;
    ctx.fillText(fmtMs(t), x, h - PAD.b + 5);
  }
  return xOf;
}

function pathSeries(
  ctx: CanvasRenderingContext2D,
  vals: ReadonlyArray<number | null>,
  t0: number,
  dt: number,
  xOf: (t: number) => number,
  yOf: (v: number) => number
): void {
  ctx.beginPath();
  let pen = false;
  for (let i = 0; i < vals.length; i++) {
    const v = vals[i];
    if (typeof v !== "number" || !Number.isFinite(v)) {
      pen = false;
      continue;
    }
    const x = xOf(t0 + i * dt);
    const y = yOf(v);
    if (!pen) ctx.moveTo(x, y);
    else ctx.lineTo(x, y);
    pen = true;
  }
  ctx.stroke();
}

/** Energia-idő görbe (ETC): dB az idő függvényében, a kiemelt csúcsok jelölve. */
export function EtcPlot({ result, label }: { result: AnalysisEtcResult; label: string }) {
  const paint: Painter = (ctx, w, h, c) => {
    const n = result.db.length;
    if (n < 2) return;
    const t0 = result.t0_ms;
    const t1 = t0 + (n - 1) * result.dt_ms;
    const xOf = drawTimeAxis(ctx, c, w, h, t0, t1);
    const plotH = h - PAD.t - PAD.b;
    const lo = -80;
    const yOf = (db: number) => PAD.t + (-Math.max(lo, Math.min(0, db)) / -lo) * plotH;
    ctx.font = "10px monospace";
    ctx.textAlign = "right";
    ctx.textBaseline = "middle";
    for (const db of [0, -20, -40, -60, -80]) {
      const y = Math.round(yOf(db)) + 0.5;
      ctx.strokeStyle = c.grid;
      ctx.beginPath();
      ctx.moveTo(PAD.l, y);
      ctx.lineTo(w - PAD.r, y);
      ctx.stroke();
      ctx.fillStyle = c.text;
      ctx.fillText(String(db), PAD.l - 5, y);
    }
    ctx.strokeStyle = c.line;
    ctx.lineWidth = 1.25;
    pathSeries(ctx, result.db, t0, result.dt_ms, xOf, yOf);
    ctx.fillStyle = c.mark;
    for (const p of result.peaks) {
      ctx.beginPath();
      ctx.arc(xOf(p.t_ms), yOf(p.db), 3, 0, Math.PI * 2);
      ctx.fill();
    }
  };
  return <PlotCanvas paint={paint} deps={[result]} label={label} testId="room-etc-canvas" />;
}

/** Lépésválasz: a normált érték (±1) az idő függvényében. */
export function StepPlot({ result, label }: { result: AnalysisStepResult; label: string }) {
  const paint: Painter = (ctx, w, h, c) => {
    const n = result.v.length;
    if (n < 2) return;
    const t0 = result.t0_ms;
    const t1 = t0 + (n - 1) * result.dt_ms;
    const xOf = drawTimeAxis(ctx, c, w, h, t0, t1);
    const plotH = h - PAD.t - PAD.b;
    const yOf = (v: number) => PAD.t + ((1.1 - Math.max(-1.1, Math.min(1.1, v))) / 2.2) * plotH;
    ctx.font = "10px monospace";
    ctx.textAlign = "right";
    ctx.textBaseline = "middle";
    for (const v of [1, 0.5, 0, -0.5, -1]) {
      const y = Math.round(yOf(v)) + 0.5;
      ctx.strokeStyle = v === 0 ? c.text : c.grid;
      ctx.beginPath();
      ctx.moveTo(PAD.l, y);
      ctx.lineTo(w - PAD.r, y);
      ctx.stroke();
      ctx.fillStyle = c.text;
      ctx.fillText(String(v), PAD.l - 5, y);
    }
    ctx.strokeStyle = c.line;
    ctx.lineWidth = 1.25;
    pathSeries(ctx, result.v, t0, result.dt_ms, xOf, yOf);
  };
  return <PlotCanvas paint={paint} deps={[result]} label={label} testId="room-step-canvas" />;
}

/** R3a: egy görbe a frekvencia-grafikonon; a szín és a vonalminta a témából, hogy színtévesztéssel is elváljon. */
export interface FreqSeries {
  id: string;
  f: ReadonlyArray<number>;
  v: ReadonlyArray<number | null>;
  style: "line" | "strong" | "text";
  dash?: number[];
}

/** A görbe stílusa a vásznon és a jelmagyarázatban: szín-token és vonalminta. */
export const SERIES_STYLE: Record<PhaseCurveStyle, { cssVar: string; dash: number[] }> = {
  line: { cssVar: "--accent-text", dash: [] },
  strong: { cssVar: "--ink", dash: [6, 3] },
  text: { cssVar: "--ink-subtle", dash: [2, 2] },
};
export type PhaseCurveStyle = "line" | "strong" | "text";

const FREQ_TICKS = [10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];

function niceStep(span: number, target: number): number {
  const raw = span / Math.max(1, target);
  const mag = Math.pow(10, Math.floor(Math.log10(Math.max(raw, 1e-9))));
  return [1, 2, 5, 10].map((m) => m * mag).find((s) => s >= raw) ?? raw;
}

function fmtTick(v: number, step: number): string {
  const digits = step >= 1 ? 0 : Math.min(3, Math.ceil(-Math.log10(step)));
  return v.toFixed(digits);
}

/**
 * R3a: log-frekvenciás grafikon több görbével (fázis, csoportkésleltetés, FDW-amplitúdó). `range` a függőleges
 * tartomány; `ticks` megadásával rögzített rácsvonalak (pl. ±180°). `wrap` burkolt fázisnál a ±180°-os átugrásnál
 * megszakítja a vonalat (ne legyen függőleges vonal). Csak a motor `analysis_result` tömbjeiből rajzol.
 */
export function FreqPlot({
  series,
  range,
  ticks,
  wrap = false,
  label,
  testId,
}: {
  series: FreqSeries[];
  range: [number, number];
  ticks?: number[];
  wrap?: boolean;
  label: string;
  testId: string;
}) {
  const paint: Painter = (ctx, w, h, c) => {
    const first = series.find((s) => s.f.length > 1);
    if (!first) return;
    const fLo = Math.log10(first.f[0]!);
    const fHi = Math.log10(first.f[first.f.length - 1]!);
    const plotW = w - PAD.l - PAD.r;
    const plotH = h - PAD.t - PAD.b;
    const [lo, hi] = range;
    const xOf = (f: number) => PAD.l + ((Math.log10(f) - fLo) / Math.max(1e-9, fHi - fLo)) * plotW;
    const yOf = (v: number) => PAD.t + ((hi - Math.max(lo, Math.min(hi, v))) / Math.max(1e-9, hi - lo)) * plotH;

    ctx.font = "10px monospace";
    ctx.lineWidth = 1;
    ctx.textAlign = "center";
    ctx.textBaseline = "top";
    for (const f of FREQ_TICKS) {
      if (f < first.f[0]! * 0.999 || f > first.f[first.f.length - 1]! * 1.001) continue;
      const x = Math.round(xOf(f)) + 0.5;
      ctx.strokeStyle = c.grid;
      ctx.beginPath();
      ctx.moveTo(x, PAD.t);
      ctx.lineTo(x, h - PAD.b);
      ctx.stroke();
      ctx.fillStyle = c.text;
      ctx.fillText(f >= 1000 ? `${f / 1000}k` : String(f), x, h - PAD.b + 5);
    }
    const step = ticks ? 0 : niceStep(hi - lo, 6);
    const yTicks = ticks ?? [];
    if (!ticks) for (let v = Math.ceil(lo / step) * step; v <= hi + 1e-9; v += step) yTicks.push(v);
    ctx.textAlign = "right";
    ctx.textBaseline = "middle";
    for (const v of yTicks) {
      const y = Math.round(yOf(v)) + 0.5;
      ctx.strokeStyle = Math.abs(v) < 1e-9 ? c.text : c.grid;
      ctx.beginPath();
      ctx.moveTo(PAD.l, y);
      ctx.lineTo(w - PAD.r, y);
      ctx.stroke();
      ctx.fillStyle = c.text;
      ctx.fillText(ticks ? String(v) : fmtTick(v, step), PAD.l - 5, y);
    }

    ctx.save();
    ctx.beginPath();
    ctx.rect(PAD.l, PAD.t, plotW, plotH);
    ctx.clip();
    for (const s of series) {
      ctx.strokeStyle = s.style === "line" ? c.line : s.style === "strong" ? c.strong : c.text;
      ctx.lineWidth = s.style === "line" ? 1.5 : 1.25;
      ctx.setLineDash(s.dash ?? SERIES_STYLE[s.style].dash);
      ctx.beginPath();
      let pen = false;
      let prev: number | null = null;
      const n = Math.min(s.f.length, s.v.length);
      for (let i = 0; i < n; i++) {
        const v = s.v[i];
        const f = s.f[i]!;
        if (typeof v !== "number" || !Number.isFinite(v) || !(f > 0)) {
          pen = false;
          prev = null;
          continue;
        }
        if (wrap && prev !== null && Math.abs(v - prev) > 180) pen = false;
        const x = xOf(f);
        const y = yOf(v);
        if (!pen) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
        pen = true;
        prev = v;
      }
      ctx.stroke();
    }
    ctx.restore();
    ctx.setLineDash([]);
  };
  return <PlotCanvas paint={paint} deps={[series, range[0], range[1], wrap]} label={label} testId={testId} />;
}

const CSD_RANGE_DB = 60;

/**
 * Vízesés (CSD): a szeletek hátulról előre, egymás mögött eltolva, a vonal alatt kitöltve (rejtett vonal elhagyása);
 * a függőleges skála `CSD_RANGE_DB` dB. A három.js-es élő vízesés külön marad; ez a mért IR statikus képe.
 */
export function CsdPlot({ result, label }: { result: AnalysisCsdResult; label: string }) {
  const paint: Painter = (ctx, w, h, c) => {
    const slices = result.db.length;
    const nf = result.f.length;
    if (slices < 1 || nf < 2) return;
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

    // frekvencia-rács az első (legközelebbi) szelet alján
    ctx.font = "10px monospace";
    ctx.textAlign = "center";
    ctx.textBaseline = "top";
    for (const f of [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000]) {
      if (f < result.f[0]! || f > result.f[nf - 1]!) continue;
      const x = Math.round(xOf(f, 0)) + 0.5;
      ctx.strokeStyle = c.grid;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(x, baseY(0));
      ctx.lineTo(xOf(f, slices - 1), baseY(slices - 1));
      ctx.stroke();
      ctx.fillStyle = c.text;
      ctx.fillText(f >= 1000 ? `${f / 1000}k` : String(f), x, h - PAD.b + 5);
    }

    for (let s = slices - 1; s >= 0; s--) {
      const row = result.db[s]!;
      const pts: Array<[number, number]> = [];
      for (let i = 0; i < nf; i++) {
        const v = row[i];
        pts.push([xOf(result.f[i]!, s), yOf(typeof v === "number" && Number.isFinite(v) ? v : -CSD_RANGE_DB, s)]);
      }
      ctx.beginPath();
      ctx.moveTo(pts[0]![0], baseY(s));
      for (const [x, y] of pts) ctx.lineTo(x, y);
      ctx.lineTo(pts[nf - 1]![0], baseY(s));
      ctx.closePath();
      ctx.fillStyle = c.bg;
      ctx.fill();
      ctx.strokeStyle = s === 0 ? c.strong : c.line;
      ctx.globalAlpha = s === 0 ? 1 : 0.35 + 0.55 * (1 - s / Math.max(1, slices - 1));
      ctx.lineWidth = s === 0 ? 1.5 : 1;
      ctx.beginPath();
      pts.forEach(([x, y], i) => (i === 0 ? ctx.moveTo(x, y) : ctx.lineTo(x, y)));
      ctx.stroke();
      ctx.globalAlpha = 1;
    }

    // idő-felirat az első és az utolsó szeletnél (jobb szél)
    ctx.textAlign = "left";
    ctx.textBaseline = "middle";
    ctx.fillStyle = c.text;
    const sLast = slices - 1;
    ctx.fillText(`${fmtMs(result.t_ms[0] ?? 0)} ms`, Math.min(w - 44, xOf(result.f[nf - 1]!, 0) + 3), baseY(0) - 4);
    if (sLast > 0) {
      ctx.fillText(
        `${fmtMs(result.t_ms[sLast] ?? 0)} ms`,
        Math.min(w - 44, xOf(result.f[nf - 1]!, sLast) + 3),
        baseY(sLast) - 4
      );
    }
  };
  return (
    <PlotCanvas paint={paint} deps={[result]} label={label} testId="room-csd-canvas" heightClass="h-[260px]" />
  );
}
