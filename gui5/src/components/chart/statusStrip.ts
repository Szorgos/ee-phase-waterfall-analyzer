// B2b: a javíthatóság sávcsíkja a Közös fázis grafikon fölött (terv 3.1/2, a `bandStrip` mintájára, külön sorban, a
// görbéket nem takarja). Négy állapot, mindegyik szín ÉS minta ÉS szöveg (R15), így színtévesztéssel és szürke
// nyomtatásban is olvasható:
//  - javítható: kiemelőszínű kitöltés;
//  - nincs mit javítani: vékony alsó vonal;
//  - nem javítható: ferde csíkozás (`--warn`);
//  - nem vizsgált (a sávon kívül): szürke, csíkozás nélkül.
// A felirat csak akkor látszik, ha kifér; ha nem, a kurzor és a sávlista mondja meg.

import { uiColor, type ChartLayers, type StripGeom } from "@/components/chart/MeasureChart";

export const STATUS_STRIP_H = 20;

export type StripState = "correctable" | "nothing" | "not_correctable" | "mixed" | "outside";

export interface StripSegment {
  loHz: number;
  hiHz: number;
  state: StripState;
  label: string;
}

/** A rácspontos szakasz széle a két rácspont között (96 pont/oktáv: fél lépés = 1/192 oktáv). */
export const HALF_STEP = Math.pow(2, 1 / 192);
const HATCH_GAP = 6;
const OUTSIDE_ALPHA = 0.35;

/** A szakasz képpontjai a csík szélességére vágva. */
function segPx(g: StripGeom, lo: number, hi: number): [number, number] | null {
  const a = Math.max(g.l, Math.min(g.l + g.w, g.xOf(lo)));
  const b = Math.max(g.l, Math.min(g.l + g.w, g.xOf(hi)));
  return b - a >= 0.5 ? [a, b] : null;
}

export function statusStrip(segments: readonly StripSegment[]): NonNullable<ChartLayers["strip"]> {
  return {
    height: STATUS_STRIP_H,
    draw: (ctx, g) => {
      const c = g.colors;
      const top = 2;
      const h = g.h - 4;
      ctx.font = "10px Inter, system-ui, sans-serif";
      ctx.textAlign = "center";
      ctx.textBaseline = "middle";
      for (const s of segments) {
        const px = segPx(g, s.loHz, s.hiHz);
        if (!px) continue;
        const [x0, x1] = px;
        const w = x1 - x0;
        let ink = c.strong;
        ctx.save();
        ctx.beginPath();
        ctx.rect(x0, top, w, h);
        ctx.clip();
        if (s.state === "correctable") {
          ctx.fillStyle = uiColor(c, "--accent");
          ctx.fillRect(x0, top, w, h);
          ink = c.bg;
        } else if (s.state === "nothing") {
          ctx.fillStyle = uiColor(c, "--ink-muted");
          ctx.fillRect(x0, top + h - 2, w, 2);
        } else if (s.state === "outside") {
          ctx.globalAlpha = OUTSIDE_ALPHA;
          ctx.fillStyle = c.grid;
          ctx.fillRect(x0, top, w, h);
          ctx.globalAlpha = 1;
          ink = c.text;
        } else {
          // nem javítható (és a rövid, vegyes okú szakaszok): ferde csíkozás
          ctx.strokeStyle = uiColor(c, "--warn");
          ctx.lineWidth = 1;
          ctx.beginPath();
          for (let x = x0 - h; x < x1; x += HATCH_GAP) {
            ctx.moveTo(x, top + h);
            ctx.lineTo(x + h, top);
          }
          ctx.stroke();
        }
        ctx.restore();
        const tw = ctx.measureText(s.label).width;
        if (tw <= w - 6) {
          const cx = (x0 + x1) / 2;
          if (s.state === "not_correctable" || s.state === "mixed") {
            // A csíkozáson a felirat saját háttéren (olvashatóság)
            ctx.fillStyle = c.bg;
            ctx.fillRect(cx - tw / 2 - 2, top + 2, tw + 4, h - 4);
          }
          ctx.fillStyle = ink;
          ctx.fillText(s.label, cx, top + h / 2 + 0.5);
        }
      }
    },
  };
}
