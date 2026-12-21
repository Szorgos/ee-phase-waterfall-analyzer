// B2b: a Közös fázis nézet rétegei a görbék alatt (terv 3.1, R20-kiegészítés): a motor javítható sávjai, a vizsgált
// sávon kívüli rész, a ±0,2 ms-os „zajküszöb” sáv és az egyezés lépcsős küszöbvonala. Csak a kapott adatból rajzol:
// a javítható sáv mindig a motor `correctable` listája, soha a felület becslése.

import { uiColor, type ChartLayers, type LayerGeom } from "@/components/chart/MeasureChart";

/** A sávon kívüli rész kitöltése (mint a meglévő `shadeBelow`). */
const OUTSIDE_ALPHA = 0.35;
/** A ±0,2 ms sáv kitöltése (`--ink-muted`, 8 %). */
const NOISE_ALPHA = 0.08;
const DASH = [4, 3] as const;

export interface CorrectableLayerSpec {
  /** A motor javítható sávjai (`correctable`), Hz. */
  correctable: ReadonlyArray<readonly [number, number]>;
  /** A vizsgált sáv; alatta és fölötte halvány kitöltés. */
  bandLoHz: number;
  bandHiHz: number;
  /** Késleltetés módban: a ±küszöb (ms) sáv és a felirata a jobb szélen („±0,2 ms”). */
  noise?: { ms: number; label: string } | null;
  /** Az egyezés grafikonján: lépcsős küszöbvonal (`lo` a `splitHz`-ig, felette `hi`) és a felirata. */
  threshold?: { lo: number; hi: number; splitHz: number; label: string } | null;
}

/** A vízszintes képpont-tartomány a rajz keretére vágva (`null`, ha kívül esik). */
function span(g: LayerGeom, lo: number, hi: number): [number, number] | null {
  const a = Math.max(g.plot.l, Math.min(g.plot.l + g.plot.w, g.xOf(lo)));
  const b = Math.max(g.plot.l, Math.min(g.plot.l + g.plot.w, g.xOf(hi)));
  return b > a ? [a, b] : null;
}

export function correctableUnder(spec: CorrectableLayerSpec): NonNullable<ChartLayers["under"]> {
  return (ctx, g) => {
    const { plot, colors: c } = g;
    // A vizsgált sávon kívül (mindkét oldalon)
    ctx.save();
    ctx.globalAlpha = OUTSIDE_ALPHA;
    ctx.fillStyle = c.grid;
    for (const [lo, hi] of [
      [g.domain[0], spec.bandLoHz],
      [spec.bandHiHz, g.domain[1]],
    ] as const) {
      const s = lo < hi ? span(g, lo, hi) : null;
      if (s) ctx.fillRect(s[0], plot.t, s[1] - s[0], plot.h);
    }
    ctx.restore();

    // A javítható sávok: teljes magasságú halvány kitöltés, a széleken 1 px kiemelőszínű vonal
    ctx.save();
    for (const [lo, hi] of spec.correctable) {
      const s = span(g, lo, hi);
      if (!s) continue;
      ctx.fillStyle = uiColor(c, "--accent-soft");
      ctx.fillRect(s[0], plot.t, s[1] - s[0], plot.h);
      ctx.strokeStyle = uiColor(c, "--accent");
      ctx.lineWidth = 1;
      ctx.beginPath();
      for (const x of s) {
        ctx.moveTo(Math.round(x) + 0.5, plot.t);
        ctx.lineTo(Math.round(x) + 0.5, plot.t + plot.h);
      }
      ctx.stroke();
    }
    ctx.restore();

    // ±küszöb sáv (késleltetés módban): ami benne marad, az „nincs mit javítani”
    if (spec.noise) {
      const y1 = g.yOf(spec.noise.ms);
      const y0 = g.yOf(-spec.noise.ms);
      const muted = uiColor(c, "--ink-muted");
      ctx.save();
      ctx.globalAlpha = NOISE_ALPHA;
      ctx.fillStyle = muted;
      ctx.fillRect(plot.l, Math.min(y0, y1), plot.w, Math.abs(y0 - y1));
      ctx.globalAlpha = 1;
      ctx.strokeStyle = muted;
      ctx.lineWidth = 1;
      ctx.setLineDash([...DASH]);
      ctx.beginPath();
      for (const y of [y0, y1]) {
        ctx.moveTo(plot.l, Math.round(y) + 0.5);
        ctx.lineTo(plot.l + plot.w, Math.round(y) + 0.5);
      }
      ctx.stroke();
      ctx.setLineDash([]);
      ctx.fillStyle = muted;
      ctx.font = "10px Inter, system-ui, sans-serif";
      ctx.textAlign = "right";
      ctx.textBaseline = "bottom";
      ctx.fillText(spec.noise.label, plot.l + plot.w - 4, Math.min(y0, y1) - 2);
      ctx.restore();
    }

    // Lépcsős küszöbvonal (az egyezés grafikonján); nem görbe, ezért nincs a jelmagyarázatban
    if (spec.threshold) {
      const th = spec.threshold;
      const muted = uiColor(c, "--ink-muted");
      const xs = Math.max(plot.l, Math.min(plot.l + plot.w, g.xOf(th.splitHz)));
      const yLo = Math.round(g.yOf(th.lo)) + 0.5;
      const yHi = Math.round(g.yOf(th.hi)) + 0.5;
      ctx.save();
      ctx.strokeStyle = muted;
      ctx.lineWidth = 1;
      ctx.setLineDash([...DASH]);
      ctx.beginPath();
      ctx.moveTo(plot.l, yLo);
      ctx.lineTo(xs, yLo);
      ctx.lineTo(xs, yHi);
      ctx.lineTo(plot.l + plot.w, yHi);
      ctx.stroke();
      ctx.setLineDash([]);
      ctx.fillStyle = muted;
      ctx.font = "10px Inter, system-ui, sans-serif";
      ctx.textAlign = "right";
      ctx.textBaseline = "top";
      ctx.fillText(th.label, plot.l + plot.w - 4, Math.max(yLo, yHi) + 3);
      ctx.restore();
    }
  };
}
