// A szintet színnel mutató rajzok (spektrogram, vízesés) közös részei: színskála-oszlop, csíkozás, a cellák simított
// képe, kettős vonal. Tiszta vászonrajz, állapot nincs benne.

import type { ChartColors } from "@/components/chart/MeasureChart";

/** A skálaoszlop helye a rajz jobb szélén, a feliratával együtt. */
export const HEAT_SCALE_W = 54;
/** A színskála mélysége: a legnagyobb értéktől (0 dB) ennyi fér bele; ami halkabb, a skála alsó színe. */
export const HEAT_RANGE_DB = 60;

/** A skála két vége (dB). */
export type HeatRange = readonly [number, number];
const HEAT_RANGE: HeatRange = [-HEAT_RANGE_DB, 0];

/** Az érték helye a skálán: 0 = az alja, 1 = a legerősebb. */
export function heatPosition(db: number, [lo, hi]: HeatRange = HEAT_RANGE): number {
  return Math.max(0, Math.min(1, (db - lo) / (hi - lo)));
}

export function heatColorAt(lut: readonly string[], db: number): string {
  return lut[Math.round(heatPosition(db) * (lut.length - 1))]!;
}

/** Színskála dB-felirattal: `x` az oszlop bal széle, `t` és `h` a rajzterület teteje és magassága. */
export function drawHeatScale(ctx: CanvasRenderingContext2D, lut: readonly string[], c: ChartColors, x: number, t: number, h: number) {
  const w = 10;
  ctx.save();
  ctx.globalAlpha = 1;
  ctx.setLineDash([]);
  lut.forEach((color, i) => {
    ctx.fillStyle = color;
    ctx.fillRect(x, Math.floor(t + h * (1 - (i + 1) / lut.length)), w, Math.ceil(h / lut.length) + 1);
  });
  ctx.strokeStyle = c.grid;
  ctx.lineWidth = 1;
  ctx.strokeRect(x + 0.5, t + 0.5, w, h - 1);
  ctx.font = "10px monospace";
  ctx.fillStyle = c.text;
  ctx.textAlign = "left";
  ctx.textBaseline = "middle";
  for (let db = 0; db >= -HEAT_RANGE_DB; db -= 20) {
    const y = t + h * (1 - heatPosition(db));
    ctx.fillText(db === 0 ? "0" : `−${-db}`, x + w + 4, Math.max(t + 5, Math.min(t + h - 5, y)));
  }
  ctx.textAlign = "center";
  ctx.textBaseline = "alphabetic";
  ctx.fillText("dB", x + w / 2, t - 5);
  ctx.restore();
}

/**
 * Fekvő színskála a kép fölött, a jobb szélhez (`right`) igazítva, a két végén a szinttel: „−60 dB ▬▬▬ 0 dB”. Így a jobb margó
 * szabad marad, és a kép frekvenciatengelye egybeesik a fölötte álló görbéével.
 */
export function drawHeatScaleRow(ctx: CanvasRenderingContext2D, lut: readonly string[], c: ChartColors, right: number, y: number, [lo, hi]: HeatRange = HEAT_RANGE) {
  const text = (db: number) => `${Math.round(db * 10) / 10}`.replace("-", "−") + " dB";
  const w = 96;
  const h = 8;
  ctx.save();
  ctx.globalAlpha = 1;
  ctx.setLineDash([]);
  ctx.font = "10px monospace";
  ctx.fillStyle = c.text;
  ctx.textAlign = "right";
  ctx.textBaseline = "middle";
  ctx.fillText(text(hi), right, y);
  const x = right - ctx.measureText(text(hi)).width - 6 - w;
  ctx.fillText(text(lo), x - 6, y);
  lut.forEach((color, i) => {
    ctx.fillStyle = color;
    ctx.fillRect(Math.floor(x + (w * i) / lut.length), y - h / 2, Math.ceil(w / lut.length) + 1, h);
  });
  ctx.strokeStyle = c.grid;
  ctx.lineWidth = 1;
  ctx.strokeRect(Math.floor(x) + 0.5, y - h / 2 - 0.5, w, h + 1);
  ctx.restore();
}

/** Ferde csíkozás: „nem dönthető el” (minta, nem szín, hogy a halk résszel ne legyen összetéveszthető). */
export function hatch(ctx: CanvasRenderingContext2D, x: number, y: number, w: number, h: number, color: string) {
  if (!(w > 0) || !(h > 0)) return;
  ctx.save();
  ctx.beginPath();
  ctx.rect(x, y, w, h);
  ctx.clip();
  ctx.strokeStyle = color;
  ctx.globalAlpha = 0.45;
  ctx.lineWidth = 1;
  ctx.setLineDash([]);
  ctx.beginPath();
  for (let i = -h; i < w; i += 7) {
    ctx.moveTo(x + i, y + h);
    ctx.lineTo(x + i + h, y);
  }
  ctx.stroke();
  ctx.restore();
}

/** Vonal a háttér színével körvonalazva: világos és sötét cellák fölött is látszik. */
export function outlinedPath(ctx: CanvasRenderingContext2D, c: ChartColors, width: number, dash: number[], path: () => void) {
  ctx.save();
  ctx.lineJoin = "round";
  for (const [color, w, d] of [
    [c.bg, width + 2, []],
    [c.strong, width, dash],
  ] as const) {
    ctx.strokeStyle = color;
    ctx.lineWidth = w;
    ctx.setLineDash([...d]);
    ctx.beginPath();
    path();
    ctx.stroke();
  }
  ctx.restore();
}

/** Halk, szaggatott függőleges vonal: a szöveg és a háttér színe felváltva, ezért világos és sötét cellák fölött is látszik. */
export function quietDash(ctx: CanvasRenderingContext2D, c: ChartColors, x: number, y0: number, y1: number) {
  ctx.save();
  ctx.lineWidth = 1;
  ctx.globalAlpha = 0.6;
  ctx.setLineDash([3, 3]);
  for (const [color, offset] of [
    [c.strong, 0],
    [c.bg, 3],
  ] as const) {
    ctx.strokeStyle = color;
    ctx.lineDashOffset = offset;
    ctx.beginPath();
    ctx.moveTo(Math.round(x) + 0.5, y0);
    ctx.lineTo(Math.round(x) + 0.5, y1);
    ctx.stroke();
  }
  ctx.restore();
}

/** Felirat a háttér színű mezőn (a cellák fölött is olvasható). A visszatérés: a mező bal és jobb széle. */
export function labelChip(ctx: CanvasRenderingContext2D, c: ChartColors, text: string, x: number, y: number, align: "left" | "right" | "center"): [number, number] {
  ctx.save();
  ctx.font = "11px Inter, system-ui, sans-serif";
  ctx.setLineDash([]);
  const w = ctx.measureText(text).width + 8;
  const l = align === "left" ? x : align === "right" ? x - w : x - w / 2;
  ctx.globalAlpha = 0.85;
  ctx.fillStyle = c.bg;
  if (typeof ctx.roundRect === "function") {
    ctx.beginPath();
    ctx.roundRect(l, y - 7, w, 14, 4);
    ctx.fill();
  } else ctx.fillRect(l, y - 7, w, 14);
  ctx.globalAlpha = 1;
  ctx.fillStyle = c.strong;
  ctx.textAlign = "left";
  ctx.textBaseline = "middle";
  ctx.fillText(text, l + 4, y + 0.5);
  ctx.restore();
  return [l, l + w];
}

/**
 * Egyenletes rácsú cellák simított képe: az `(ix, iy)` cella közepe a `rect` arányos helyén van (`iy = 0` alul), a cellák
 * között a vászon átmenetet képez, ezért nem látszanak külön téglalapok. `null`: átlátszó cella.
 */
export function drawCells(
  ctx: CanvasRenderingContext2D,
  nx: number,
  ny: number,
  valueAt: (ix: number, iy: number) => number | null | undefined,
  lut: readonly string[],
  rect: { x: number; y: number; w: number; h: number },
  range: HeatRange = HEAT_RANGE
) {
  if (nx < 1 || ny < 1) return;
  const off = document.createElement("canvas");
  off.width = nx;
  off.height = ny;
  const o = off.getContext("2d");
  if (!o) return;
  const rgb = lut.map((s) => [parseInt(s.slice(1, 3), 16), parseInt(s.slice(3, 5), 16), parseInt(s.slice(5, 7), 16)] as const);
  const img = o.createImageData(nx, ny);
  for (let iy = 0; iy < ny; iy++) {
    for (let ix = 0; ix < nx; ix++) {
      const v = valueAt(ix, iy);
      if (typeof v !== "number" || !Number.isFinite(v)) continue;
      const [r, g, b] = rgb[Math.round(heatPosition(v, range) * (rgb.length - 1))]!;
      const p = ((ny - 1 - iy) * nx + ix) * 4;
      img.data[p] = r;
      img.data[p + 1] = g;
      img.data[p + 2] = b;
      img.data[p + 3] = 255;
    }
  }
  o.putImageData(img, 0, 0);
  ctx.save();
  ctx.imageSmoothingEnabled = true;
  ctx.imageSmoothingQuality = "high";
  ctx.drawImage(off, rect.x, rect.y, rect.w, rect.h);
  ctx.restore();
}
