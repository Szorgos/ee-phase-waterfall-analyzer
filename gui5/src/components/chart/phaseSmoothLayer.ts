// S10-M3: a Közös fázis grafikon segédvonala (terv 6.1/1d, 4.2). Vízszintes szaggatott vonal a javítás sávjának mért
// csúcsánál, csak a sáv szélességében. Mérési jelölés: nem célgörbe, nem korlát, és a program eltérést nem számol
// hozzá. Nem görbe, ezért nincs a jelmagyarázatban; a felirata a vonal fölött áll.

import { uiColor, type ChartLayers, type LayerGeom } from "@/components/chart/MeasureChart";

const DASH = [6, 3] as const;

export interface HelperLineSpec {
  ms: number;
  loHz: number;
  hiHz: number;
  label: string;
}

export function drawHelperLine(ctx: CanvasRenderingContext2D, g: LayerGeom, spec: HelperLineSpec): void {
  const { plot, colors: c } = g;
  const clampX = (x: number) => Math.max(plot.l, Math.min(plot.l + plot.w, x));
  const x0 = clampX(g.xOf(spec.loHz));
  const x1 = clampX(g.xOf(spec.hiHz));
  const y = Math.round(g.yOf(spec.ms)) + 0.5;
  if (!(x1 > x0) || y < plot.t || y > plot.t + plot.h) return;
  const ink = c.text;
  ctx.save();
  ctx.strokeStyle = ink;
  ctx.globalAlpha = 0.75;
  ctx.lineWidth = 1;
  ctx.setLineDash([...DASH]);
  ctx.beginPath();
  ctx.moveTo(x0, y);
  ctx.lineTo(x1, y);
  ctx.stroke();
  ctx.setLineDash([]);
  ctx.globalAlpha = 1;
  ctx.fillStyle = uiColor(c, "--ink-muted");
  ctx.font = "10px Inter, system-ui, sans-serif";
  ctx.textAlign = "left";
  ctx.textBaseline = "bottom";
  // Átlátszatlan háttér a felirat mögött, hogy a görbén is olvasható maradjon
  const w = ctx.measureText?.(spec.label)?.width ?? 0;
  if (w > 0) {
    ctx.fillStyle = c.bg;
    ctx.fillRect(x0 + 2, y - 15, w + 4, 13);
    ctx.fillStyle = uiColor(c, "--ink-muted");
  }
  ctx.fillText(spec.label, x0 + 4, y - 3);
  ctx.restore();
}

/** Több „alatta” réteg egymás után (a meglévő réteg + a segédvonal). */
export function composeUnder(
  ...layers: Array<ChartLayers["under"] | null | undefined>
): NonNullable<ChartLayers["under"]> {
  return (ctx, g) => {
    for (const l of layers) if (l) l(ctx, g);
  };
}
