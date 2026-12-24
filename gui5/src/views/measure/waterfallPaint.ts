// A mért vízesés 2D része: a színek összeállítása a témából, a feliratok, és az álló, szemből nézett kép ott, ahol nincs
// WebGL. Az álló kép ugyanabból a felületből és kamerából készül, mint a 3D-s, ezért a feliratok is ugyanazok.

import { uiColor, type ChartColors } from "@/components/chart/MeasureChart";
import {
  BOX_D,
  BOX_W,
  freqMarks,
  freqU,
  heightAt,
  labelsOnRight,
  levelAlphas,
  levelMarks,
  lineLevel,
  project,
  ridgeEnd,
  slicePitch,
  timeMarks,
  timeU,
  type Placed,
  type WaterfallLabel,
  type WaterfallModel,
  type WaterfallRidge,
} from "@/dsp/waterfall3d";
import { mixHex } from "@/theme/chartSeries";
import { HEAT_EDGE, heatColors, type HeatScale } from "@/theme/heatRamp";
import { LINE_MIN_PX, type WaterfallLook, type WaterfallStyle } from "@/views/measure/waterfallScene";

/** Bármilyen CSS-szín hatjegyű hex alakban; az áttetszőt a megadott alapra (`under`) keveri. */
export function cssToHex(css: string, under: string): string {
  const s = css.trim();
  if (/^#[0-9a-f]{6}$/i.test(s)) return s.toLowerCase();
  const m = /^rgba?\(\s*([\d.]+)[\s,]+([\d.]+)[\s,]+([\d.]+)(?:[\s,/]+([\d.]+)(%?))?\s*\)$/i.exec(s);
  let rgb: number[] | null = null;
  let a = 1;
  if (m) {
    rgb = [Number(m[1]), Number(m[2]), Number(m[3])];
    if (m[4] !== undefined) a = Number(m[4]) / (m[5] ? 100 : 1);
  } else {
    // Más alak (név, oklch, color-mix): a böngésző váltja át
    const c = document.createElement("canvas");
    c.width = c.height = 1;
    const ctx = c.getContext("2d");
    if (!ctx) return under;
    ctx.fillStyle = under;
    ctx.fillRect(0, 0, 1, 1);
    ctx.fillStyle = s;
    ctx.fillRect(0, 0, 1, 1);
    const px = ctx.getImageData(0, 0, 1, 1)?.data;
    if (!px) return under;
    rgb = [px[0]!, px[1]!, px[2]!];
  }
  const hex = `#${rgb.map((v) => Math.max(0, Math.min(255, Math.round(v))).toString(16).padStart(2, "0")).join("")}`;
  return a >= 1 ? hex : mixHex(under, hex, a);
}

const lum = (hex: string) => {
  const n = parseInt(hex.slice(1), 16);
  return (0.2126 * ((n >> 16) & 255) + 0.7152 * ((n >> 8) & 255) + 0.0722 * (n & 255)) / 255;
};

/** A rajz színei a téma kiolvasott színeiből; `bg` a kártya háttere, amin a kép áll. */
export function lookOf(c: ChartColors, bg: string, style: WaterfallStyle, colorBy: "time" | "level", scale: HeatScale): WaterfallLook {
  const ink = cssToHex(c.strong, bg);
  const lut = heatColors(scale, { bg }, 256);
  // Idő szerinti színnél a legkorábbi szelet van a háttérhez a legközelebb, így elöl a hosszan zengő hang a legerősebb folt
  const near = Math.abs(lum(lut[0]!) - lum(bg)) <= Math.abs(lum(lut[lut.length - 1]!) - lum(bg));
  return {
    style,
    colorBy,
    lut,
    timeLut: near ? lut : [...lut].reverse(),
    bg,
    ink,
    grid: mixHex(bg, ink, 0.1),
    gridStrong: mixHex(bg, ink, 0.24),
    accent: cssToHex(uiColor(c, "--accent"), bg),
    edgeDark: HEAT_EDGE[scale].dark,
    edgeLight: HEAT_EDGE[scale].light,
  };
}

export const LABEL_PX = 11;
export const labelFont = (family: string, strong: boolean) => `${strong ? "600 " : ""}${LABEL_PX}px ${family}`;

/** A feliratok halvány udvarral (a felület fölött is olvashatók), a megnevezett pontok kis körrel. */
export function paintLabels(ctx: CanvasRenderingContext2D, labels: readonly WaterfallLabel[], look: WaterfallLook, family: string, cursor: boolean): void {
  ctx.save();
  ctx.lineJoin = "round";
  ctx.textBaseline = "middle";
  const quiet = mixHex(look.bg, look.ink, 0.62);
  for (const l of labels) {
    if (l.dot) {
      ctx.beginPath();
      ctx.arc(l.dot[0], l.dot[1], cursor ? 4.5 : 3, 0, Math.PI * 2);
      ctx.fillStyle = cursor ? look.accent : look.ink;
      ctx.fill();
      ctx.lineWidth = cursor ? 2 : 1;
      ctx.strokeStyle = look.bg;
      ctx.stroke();
    }
    ctx.font = labelFont(family, l.strong);
    ctx.textAlign = l.align;
    ctx.globalAlpha = 0.85;
    ctx.strokeStyle = look.bg;
    ctx.lineWidth = 3;
    ctx.strokeText(l.text, l.x, l.y);
    ctx.globalAlpha = 1;
    ctx.fillStyle = l.strong ? look.ink : quiet;
    ctx.fillText(l.text, l.x, l.y);
  }
  ctx.restore();
}

/** Egy szelet küszöb fölötti szakaszai a képen: a teteje végig, a két végén a padlóval, a pontos metszéspontokkal. */
export function sliceOutlines(m: WaterfallModel, c: Placed, boxH: number, s: number): Array<Array<[number, number]>> {
  const z = BOX_D * timeU(m, m.t[s]!);
  const at = (i: number, y: number): [number, number] => {
    const p = project(c, [(BOX_W * i) / (m.nc - 1), boxH * y, z]);
    return [p[0], p[1]];
  };
  const y = (i: number) => m.h[s * m.nc + i]!;
  const out: Array<Array<[number, number]>> = [];
  let run: Array<[number, number]> | null = null;
  for (let i = 0; i < m.nc; i++) {
    const v = y(i);
    if (v > 0) {
      if (!run) run = [at(i > 0 ? i - 1 + -y(i - 1) / (v - y(i - 1)) : 0, 0)];
      run.push(at(i, v));
    } else if (run) {
      run.push(at(i - 1 + y(i - 1) / (y(i - 1) - v), 0));
      out.push(run);
      run = null;
    }
  }
  if (run) {
    run.push(at(m.nc - 1, 0));
    out.push(run);
  }
  return out;
}

export interface StillInput {
  model: WaterfallModel;
  placed: Placed;
  boxH: number;
  look: WaterfallLook;
  ridges: readonly WaterfallRidge[];
  cursor: { u: number; v: number } | null;
}

/** Az álló kép: a szeletek hátulról előre, mindegyik takarja a mögötte lévőket. */
export function paintStill(ctx: CanvasRenderingContext2D, { model: m, placed: c, boxH, look, ridges, cursor }: StillInput): void {
  const { w, h } = c.vp;
  ctx.save();
  ctx.globalAlpha = 1;
  ctx.fillStyle = look.bg;
  ctx.fillRect(0, 0, w, h);
  ctx.lineJoin = "round";
  const path = (pts: ReadonlyArray<readonly [number, number, number]>) => {
    ctx.beginPath();
    pts.forEach((p, i) => {
      const [x, y] = project(c, [p[0], p[1] * boxH, p[2]]);
      if (i === 0) ctx.moveTo(x, y);
      else ctx.lineTo(x, y);
    });
  };
  const line = (a: [number, number, number], b: [number, number, number], strong: boolean) => {
    path([a, b]);
    ctx.lineWidth = 1;
    ctx.strokeStyle = strong ? look.gridStrong : look.grid;
    ctx.stroke();
  };
  for (const f of freqMarks(m.win.x)) {
    const x = BOX_W * freqU(m, f);
    const strong = f === 100 || f === 1000 || f === 10000;
    line([x, 0, 0], [x, 0, BOX_D], strong);
    line([x, 0, 0], [x, 1, 0], strong);
  }
  const far = labelsOnRight(c.az) ? 0 : BOX_W;
  levelMarks(m.win.y).forEach((db, i, all) => {
    const y = (db - m.win.y[0]) / (m.win.y[1] - m.win.y[0]);
    line([0, y, 0], [BOX_W, y, 0], i === all.length - 1);
    line([far, y, 0], [far, y, BOX_D], false);
  });
  timeMarks(m.win.t).forEach((ms, i) => {
    const z = BOX_D * timeU(m, ms);
    line([0, 0, z], [BOX_W, 0, z], i === 0);
    line([far, 0, z], [far, 1, z], false);
  });
  line([0, 0, BOX_D], [BOX_W, 0, BOX_D], true);

  // Annyi szelet, amennyi elfér: a ritkítás ugyanaz, mint a 3D képen
  const on = levelAlphas(slicePitch(m, c), LINE_MIN_PX[look.style]);
  const pick = (lut: readonly string[], q: number) => lut[Math.round(Math.max(0, Math.min(1, q)) * (lut.length - 1))]!;
  const lines = look.style === "lines";
  const soft = look.style === "surface";
  const slice = (s: number) => {
    const t = timeU(m, m.t[s]!);
    const ramp = Math.max(0, t) ** 1.25;
    const front = s === m.ns - 1;
    const top = project(c, [0, boxH, BOX_D * t])[1];
    const foot = Math.max(top + 1, project(c, [0, 0, BOX_D * t])[1]);
    const fade = (color: string, k: number) => (look.colorBy === "level" ? mixHex(color, look.bg, k * (1 - t)) : color);
    const shade = (lo: number, hi: number, map: (color: string) => string) => {
      const g = ctx.createLinearGradient(0, top, 0, foot);
      for (let k = 0; k <= 6; k++) {
        const up = 1 - k / 6;
        const color = look.colorBy === "level" ? pick(look.lut, 0.3 + 0.54 * up) : pick(look.timeLut, lo + (hi - lo) * ramp + 0.07 * up - 0.035);
        g?.addColorStop(k / 6, map(color));
      }
      return g;
    };
    const edge = (color: string) => (lum(color) < 0.3 ? mixHex(color, look.edgeLight, 0.3) : mixHex(color, look.edgeDark, 0.45));
    for (const pts of sliceOutlines(m, c, boxH, s)) {
      const trace = () => {
        ctx.beginPath();
        pts.forEach(([x, y], i) => (i === 0 ? ctx.moveTo(x, y) : ctx.lineTo(x, y)));
      };
      trace();
      ctx.closePath();
      ctx.globalAlpha = 1;
      ctx.fillStyle = lines ? look.bg : shade(soft ? 0.08 : 0.1, soft ? 0.78 : 0.8, (x) => fade(x, 0.3));
      ctx.fill();
      trace();
      ctx.strokeStyle = lines ? shade(0.3, 0.86, (x) => fade(x, 0.35)) : soft && !front ? look.edgeLight : shade(0.1, 0.8, (x) => edge(fade(x, 0.3)));
      ctx.globalAlpha = lines ? 1 : soft && !front ? 0.18 : 0.55 + 0.45 * t;
      ctx.lineWidth = lines ? 1.1 + 0.6 * t : front ? 1.35 : 0.9;
      ctx.stroke();
    }
    ctx.globalAlpha = 1;
  };
  const drawn = Array.from({ length: m.ns }, (_, s) => s).filter((s) => soft || on[lineLevel(s, m.ns)] >= 0.5);
  drawn.forEach(slice);

  const ridge = (u: number, to: number): Array<[number, number, number]> =>
    Array.from({ length: to + 1 }, (_, s) => [BOX_W * u, Math.max(0, heightAt(m, u, timeU(m, m.t[s]!))), BOX_D * timeU(m, m.t[s]!)]);
  if (cursor && m.ns > 1) {
    // A többi elhalványul, a kiválasztott gerinc sávja az eredeti színnel marad
    const pts = ridge(cursor.u, m.ns - 1).map((p) => project(c, [p[0], p[1] * boxH, p[2]]));
    const foot = project(c, [BOX_W * cursor.u, 0, BOX_D]);
    ctx.globalAlpha = 0.6;
    ctx.fillStyle = look.bg;
    ctx.fillRect(0, 0, w, h);
    ctx.globalAlpha = 1;
    ctx.save();
    ctx.beginPath();
    pts.forEach(([x, y], i) => (i === 0 ? ctx.moveTo(x - 11, y - 6) : ctx.lineTo(x - 11, y - 6)));
    ctx.lineTo(foot[0] - 11, foot[1]);
    ctx.lineTo(foot[0] + 11, foot[1]);
    [...pts].reverse().forEach(([x, y]) => ctx.lineTo(x + 11, y - 6));
    ctx.closePath();
    ctx.clip();
    drawn.forEach(slice);
    ctx.restore();
    ctx.strokeStyle = look.accent;
    ctx.lineWidth = 1;
    path([[BOX_W * cursor.u, 0, 0], [BOX_W * cursor.u, 0, BOX_D]]);
    ctx.stroke();
    const y = Math.max(0, heightAt(m, cursor.u, cursor.v));
    path([[BOX_W * cursor.u, 0, BOX_D * cursor.v], [BOX_W * cursor.u, y, BOX_D * cursor.v]]);
    ctx.stroke();
    ctx.lineWidth = 1.8;
    path(ridge(cursor.u, m.ns - 1));
    ctx.stroke();
  } else {
    ctx.globalAlpha = 0.6;
    ctx.strokeStyle = look.ink;
    ctx.lineWidth = 1.2;
    for (const r of ridges) {
      const to = ridgeEnd(m, r.hz);
      if (to < 1) continue;
      path(ridge(freqU(m, r.hz), to));
      ctx.stroke();
    }
  }
  ctx.restore();
}
