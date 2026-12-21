// S10-M3b: a hibás terület sávozott kiemelése a Közös fázis grafikonon (terv 6.1/1e, 4.2 – VÁLLALT KOCKÁZAT).
//
// A tulajdonos a „Plusz a hibás terület kiemelése” (B) opciót a közepes („meleg-hideg” jellegű) kockázat ismeretében
// választotta. Ezért ez EGY helyen, EGY kapcsolóval kivehető: `PHASE_SMOOTH_HIGHLIGHT = false` (vagy ennek a
// fájlnak és a `CommonPhaseView` egyetlen hívásának törlése), ha egy szabadalmi ügyvédi vélemény így kívánja.
//
// Mit jelöl (csak sávozással; szám, pontszám, „jó” jelzés és irány nélkül):
//  - `over`: ahol a beállítás egy mért völgyet a megemelt csúcs fölé tölt, és a völgyből púp lesz (M3c; a
//    beállítás utáni görbe és a megemelt csúcsszint között; a szint nem rajzolódik ki);
//  - `no_valley`: annak a szakasznak a fő hatása, amelynek a közepén nincs mért völgy (a mért és a beállítás utáni
//    görbe között).

import { uiColor, type ChartLayers, type LayerGeom } from "@/components/chart/MeasureChart";
import { addedGdMs, overfillMask, psMasks, PS_WARN, type PhaseSmoothSection } from "@/dsp/phaseSmooth";
import type { AnalysisExcessCommonResult } from "@/ws/protocol";

/** AZ EGYETLEN KAPCSOLÓ: `false` → nincs kiemelés (a figyelmeztetések, az előnézet és a segédvonal maradnak). */
export const PHASE_SMOOTH_HIGHLIGHT = true;

export interface HighlightSpan {
  kind: "over" | "no_valley";
  x: number[];
  top: number[];
  bottom: number[];
}

/** Az összefüggő rácsszakaszok, ahol a beállítás túllóg, illetve völgy nélkül késleltet. */
export function highlightSpans(
  res: Pick<AnalysisExcessCommonResult, "freq" | "excess_gd_ms" | "sr" | "correctable" | "dip_bands" | "raw_correctable">,
  sections: readonly PhaseSmoothSection[],
  band: readonly [number, number] | null
): HighlightSpan[] {
  if (!band || sections.length === 0) return [];
  const add = addedGdMs(res.freq, sections, res.sr);
  const { inBand } = psMasks(res, band);
  // Völgy nélküli szakasz (a közepén nincs javítható sáv) fő hatása: ahol a saját késése a csúcsa felénél és a
  // jelentős küszöbnél is nagyobb. A jó helyen álló szakasz szoknyáját nem jelöli (minden all-pass késleltet a
  // völgyén kívül is; azt a túllógás mutatja, ha baj).
  const lobe = res.freq.map(() => false);
  for (const s of sections) {
    if (res.correctable.some(([lo, hi]) => s.f0 >= lo && s.f0 <= hi)) continue;
    const own = addedGdMs(res.freq, [s], res.sr);
    const peak = Math.max(...own.filter((_, i) => inBand[i]));
    own.forEach((a, i) => {
      if (a > PS_WARN.sigMs && a >= 0.5 * peak) lobe[i] = true;
    });
  }
  const out: HighlightSpan[] = [];
  const collect = (kind: HighlightSpan["kind"], test: (i: number, v: number) => [number, number] | null) => {
    let cur: HighlightSpan | null = null;
    res.freq.forEach((f, i) => {
      const v = res.excess_gd_ms[i];
      const hit = inBand[i] && typeof v === "number" && Number.isFinite(v) ? test(i, v) : null;
      if (hit) {
        if (!cur) {
          cur = { kind, x: [], top: [], bottom: [] };
          out.push(cur);
        }
        cur.x.push(f);
        cur.top.push(hit[0]);
        cur.bottom.push(hit[1]);
      } else cur = null;
    });
  };
  // M3c: túllógás csak a mért völgyekben (a figyelmeztetéssel azonos maszk); a sáv alji emelkedés nem túllógás.
  // A sávozás a beállítás utáni görbe és a megemelt csúcsszint között; a szint maga nem rajzolódik ki
  const of = overfillMask(res, band, add);
  if (of.level !== null) {
    const level = of.level;
    collect("over", (i, v) => (of.mask[i] ? [v + add[i]!, level] : null));
  }
  collect("no_valley", (i, v) => (lobe[i] && add[i]! > PS_WARN.sigMs ? [v + add[i]!, v] : null));
  return out;
}

const HATCH_STEP = 6;
/** A sávozás színtokene. Nem a `--warn`: az sötét témán a javítható sáv narancs (`--accent`) kitöltésével összemosódik. */
export const HATCH_TOKEN = "--danger" as const;
/** A sávozás átlátszósága; a két irány (kereszt-sávozás) a színen túl mintában is elválasztja a javítható sávtól. */
export const HATCH_ALPHA = 0.7;

/** Kereszt-sávozás a szakaszok sokszögében (a rajz keretére vágva), a görbék alatt. */
function drawHatch(ctx: CanvasRenderingContext2D, g: LayerGeom, spans: readonly HighlightSpan[]): void {
  const { plot, colors: c } = g;
  const color = uiColor(c, HATCH_TOKEN);
  ctx.save();
  ctx.beginPath();
  ctx.rect(plot.l, plot.t, plot.w, plot.h);
  ctx.clip();
  for (const s of spans) {
    if (s.x.length === 0) continue;
    ctx.save();
    ctx.beginPath();
    s.x.forEach((x, i) => (i === 0 ? ctx.moveTo(g.xOf(x), g.yOf(s.top[i]!)) : ctx.lineTo(g.xOf(x), g.yOf(s.top[i]!))));
    for (let i = s.x.length - 1; i >= 0; i--) ctx.lineTo(g.xOf(s.x[i]!), g.yOf(s.bottom[i]!));
    ctx.closePath();
    // Egypontos szakasz is látsszon: legalább egy függőleges vonal
    ctx.strokeStyle = color;
    ctx.globalAlpha = HATCH_ALPHA;
    ctx.lineWidth = 1;
    ctx.stroke();
    ctx.clip();
    const x0 = g.xOf(s.x[0]!) - plot.h;
    const x1 = g.xOf(s.x[s.x.length - 1]!) + plot.h;
    ctx.beginPath();
    for (let x = x0; x <= x1; x += HATCH_STEP) {
      ctx.moveTo(x, plot.t + plot.h);
      ctx.lineTo(x + plot.h, plot.t);
      ctx.moveTo(x, plot.t);
      ctx.lineTo(x + plot.h, plot.t + plot.h);
    }
    ctx.stroke();
    ctx.restore();
  }
  ctx.restore();
}

/** A grafikon rétege, vagy `null`, ha a kapcsoló ki van kapcsolva vagy nincs mit jelölni. */
export function phaseSmoothHighlightLayer(
  spans: readonly HighlightSpan[],
  enabled: boolean = PHASE_SMOOTH_HIGHLIGHT
): ChartLayers["under"] | null {
  if (!enabled || spans.length === 0) return null;
  return (ctx, g) => drawHatch(ctx, g, spans);
}
