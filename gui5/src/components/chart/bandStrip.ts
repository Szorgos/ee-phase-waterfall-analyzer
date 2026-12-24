// A frekvenciagrafikonok sávnév-csíkja. A felosztás saját, semleges (nem szabvány); a határok az ISO 266 preferált
// frekvenciáin vannak. A csík külön sor a rajz fölött: a görbéket nem takarja, a rajzoló kap alacsonyabb területet.

import type { ChartColors, ChartLayers, ChartLayout, ChartPainter } from "@/components/chart/MeasureChart";
import type { ChartSeries } from "@/components/chart/chartModel";

export const STRIP_H = 14;

export interface Band {
  id: string;
  lo: number;
  hi: number;
}

export const BANDS: ReadonlyArray<Band> = [
  { id: "infra", lo: 0, hi: 20 },
  { id: "deepBass", lo: 20, hi: 63 },
  { id: "bass", lo: 63, hi: 250 },
  { id: "lowMid", lo: 250, hi: 500 },
  { id: "mid", lo: 500, hi: 2000 },
  { id: "highMid", lo: 2000, hi: 4000 },
  { id: "presence", lo: 4000, hi: 6300 },
  { id: "treble", lo: 6300, hi: 20000 },
  { id: "ultra", lo: 20000, hi: Number.POSITIVE_INFINITY },
];

/** A tartományba eső sávrészek. */
export function bandsInRange(lo: number, hi: number): Band[] {
  return BANDS.filter((b) => b.hi > lo && b.lo < hi).map((b) => ({ id: b.id, lo: Math.max(b.lo, lo), hi: Math.min(b.hi, hi) }));
}

function drawStrip(
  ctx: CanvasRenderingContext2D,
  c: ChartColors,
  layout: ChartLayout,
  domain: [number, number],
  label: (id: string) => string
) {
  const { l, w } = layout.plot;
  const right = l + w;
  ctx.save();
  ctx.setLineDash([]);
  ctx.lineWidth = 1;
  ctx.strokeStyle = c.grid;
  ctx.fillStyle = c.text;
  ctx.font = "10px Inter, system-ui, sans-serif";
  ctx.textAlign = "center";
  ctx.textBaseline = "middle";
  for (const b of bandsInRange(domain[0], domain[1])) {
    const x0 = Math.max(l, Math.min(right, layout.xOf(b.lo)));
    const x1 = Math.max(l, Math.min(right, layout.xOf(b.hi)));
    for (const x of [x0, x1]) {
      ctx.beginPath();
      ctx.moveTo(Math.round(x) + 0.5, 2);
      ctx.lineTo(Math.round(x) + 0.5, STRIP_H);
      ctx.stroke();
    }
    const text = label(b.id);
    if (ctx.measureText(text).width <= x1 - x0 - 4) ctx.fillText(text, (x0 + x1) / 2, STRIP_H / 2 + 1);
  }
  ctx.restore();
}

/**
 * A rajzoló futtatása, sávcsíkkal vagy anélkül. `label === null`: nincs csík. Csíkkal a rajzoló `h − STRIP_H`
 * magas területet kap, a visszaadott leképezés pedig már az eltolt koordinátákat adja.
 * B2b: a `top` saját csík (pl. a javíthatóság állapota) a sávnév-csík fölött; ugyanígy eltolja a rajzot.
 */
export function paintChart(
  painter: ChartPainter,
  ctx: CanvasRenderingContext2D,
  w: number,
  h: number,
  colors: ChartColors,
  visible: ChartSeries[],
  domain: [number, number],
  label: ((id: string) => string) | null,
  top: ChartLayers["strip"] | null = null
): ChartLayout | null {
  const topH = top ? top.height : 0;
  const off = topH + (label ? STRIP_H : 0);
  if (off === 0) return painter(ctx, w, h, colors, visible, domain);
  ctx.save();
  ctx.translate(0, off);
  const inner = painter(ctx, w, h - off, colors, visible, domain);
  ctx.restore();
  if (!inner) return null;
  const stripX = inner.stripX ?? inner.xOf;
  if (top) {
    ctx.save();
    top.draw(ctx, { l: inner.plot.l, w: inner.plot.w, h: topH, xOf: stripX, domain, colors });
    ctx.restore();
  }
  if (label) {
    ctx.save();
    ctx.translate(0, topH);
    drawStrip(ctx, colors, { ...inner, xOf: stripX }, domain, label);
    ctx.restore();
  }
  return {
    plot: { ...inner.plot, t: inner.plot.t + off },
    xOf: inner.xOf,
    invX: inner.invX,
    point: (s, x, v) => {
      const p = inner.point(s, x, v);
      return p ? [p[0], p[1] + off] : null;
    },
  };
}
