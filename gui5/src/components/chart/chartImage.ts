// A mérési grafikon képe: ugyanaz a rajzoló egy rejtett vászonra, címmel, megjegyzéssel, jelmagyarázattal, dátummal
// és vízjellel. A megjegyzés csak `fillText`-tel kerül a képre (sima szöveg). Hálózat nem kell.

import { applyStroke, PAD, readColors, seriesStroke, type ChartColors, type ChartLayers, type ChartPainter } from "@/components/chart/MeasureChart";
import { paintChart, STRIP_H } from "@/components/chart/bandStrip";
import { valueAt, type ChartSeries, type XAxisKind } from "@/components/chart/chartModel";

export type ImageSize = "wide" | "classic" | "dbdec";

/** A kép szélessége képpontban; a magasság `null` esetén a 25 dB/dekád arányból adódik. */
export const IMAGE_SIZES: Record<ImageSize, { w: number; h: number | null }> = {
  wide: { w: 1600, h: 900 },
  classic: { w: 1200, h: 900 },
  dbdec: { w: 1600, h: null },
};

/** A rajz logikai szélessége: a betűméret a képmérettel arányosan nő. */
const LOGICAL_W = 800;
export const DB_PER_DECADE = 25;
/** Ennyi görbe neve fér a kép aljára; a többit egy „Még N görbe” sor jelzi. */
export const LEGEND_MAX = 12;
const FONT = "Inter, system-ui, sans-serif";

/** A témacsalád világos vagy sötét színei, a felület átszínezése nélkül (egy szinkron lépés, nem villan). */
export function readThemeColors(variant: "light" | "dark"): ChartColors {
  const root = document.documentElement;
  const prev = root.getAttribute("data-theme");
  if (!prev) return readColors();
  root.setAttribute("data-theme", `${prev.replace(/-(light|dark)$/, "")}-${variant}`);
  try {
    return readColors();
  } finally {
    root.setAttribute("data-theme", prev);
  }
}

/** A rajzterület magassága (a rácsé), hogy egy dekád és 25 dB ugyanannyi képpont legyen. */
export function dbDecadePlotHeight(domain: [number, number], range: [number, number]): number {
  const decades = Math.log10(domain[1] / domain[0]);
  const perDecade = (LOGICAL_W - PAD.l - PAD.r) / decades;
  return ((range[1] - range[0]) / DB_PER_DECADE) * perDecade;
}

/** Sortörés szóhatáron; a túl hosszú szó darabolódik. A kézi sortörés megmarad. */
export function wrapText(text: string, maxW: number, measure: (s: string) => number): string[] {
  const out: string[] = [];
  for (const para of text.split(/\r?\n/)) {
    let line = "";
    for (const word of para.split(/\s+/).filter(Boolean)) {
      const next = line ? `${line} ${word}` : word;
      if (measure(next) <= maxW) {
        line = next;
        continue;
      }
      if (line) out.push(line);
      line = "";
      for (const ch of word) {
        if (line && measure(line + ch) > maxW) {
          out.push(line);
          line = "";
        }
        line += ch;
      }
    }
    out.push(line);
  }
  while (out.length > 0 && !out[out.length - 1]) out.pop();
  return out;
}

export interface ChartImageSpec {
  size: ImageSize;
  colors: ChartColors;
  painter: ChartPainter;
  /** A látható görbék. */
  series: ChartSeries[];
  domain: [number, number];
  axisKind: XAxisKind;
  yRange: [number, number];
  bandLabel: ((id: string) => string) | null;
  /** B2b: saját csík a rajz fölött (pl. a javíthatóság állapota), ahogy a grafikonon. */
  topStrip?: ChartLayers["strip"] | null;
  title: string;
  /** Jelmagyarázat a kép alján; `null` = nincs (a vízesés szeleteit a rajz maga feliratozza). */
  legend: { more: (n: number) => string } | null;
  comment: string;
  date: string | null;
  watermark: boolean;
  /** Csak a rögzített kurzor kerül a képre. */
  cursor: { x: number; text: string; value: (v: number) => string } | null;
  /** J3: a kép alsó sorába kiírt látható tartomány (pl. „100 Hz – 1,00 kHz, −12,0 dB – +12,0 dB”). */
  rangeText?: string | null;
  /** J4b: kiegészítő megjegyzés a kép láblécébe a tartománysor mellé (pl. megjelenítési simítás). */
  exportNote?: string | null;
}

const seriesColor = seriesStroke;

export function renderChartImage(spec: ChartImageSpec): HTMLCanvasElement {
  const { colors: c, series, domain } = spec;
  const dims = IMAGE_SIZES[spec.size];
  const scale = dims.w / LOGICAL_W;
  const canvas = document.createElement("canvas");
  canvas.dir = "ltr"; // a rejtett vászonra a stíluslap nem hat: a tengely felirata héberül is balról jobbra
  const measureCtx = canvas.getContext("2d");
  if (!measureCtx) throw new Error("canvas 2d");

  measureCtx.font = `12px ${FONT}`;
  const commentLines = wrapText(spec.comment.slice(0, 600), LOGICAL_W - 24, (s) => measureCtx.measureText(s).width).slice(0, 6);
  const headH = 30 + commentLines.length * 16 + (spec.cursor ? 16 : 0);
  const listed = spec.legend ? series.slice(0, LEGEND_MAX) : [];
  const rest = spec.legend ? series.length - listed.length : 0;
  const cols = listed.length > 1 ? 2 : 1;
  const legendH = Math.ceil(listed.length / cols) * 17 + (rest > 0 ? 17 : 0) + 6;
  const footH = spec.date || spec.watermark || spec.rangeText || spec.exportNote ? 22 : 6;
  const stripH = (spec.bandLabel ? STRIP_H : 0) + (spec.topStrip ? spec.topStrip.height : 0);

  const chartH =
    dims.h === null
      ? Math.round(dbDecadePlotHeight(domain, spec.yRange) + PAD.t + PAD.b + stripH)
      : Math.max(150, dims.h / scale - headH - legendH - footH);
  const logicalH = headH + chartH + legendH + footH;

  canvas.width = dims.w;
  canvas.height = dims.h ?? Math.round(logicalH * scale);
  const ctx = canvas.getContext("2d")!;
  ctx.setTransform(scale, 0, 0, scale, 0, 0);
  ctx.fillStyle = c.bg;
  ctx.fillRect(0, 0, LOGICAL_W, canvas.height / scale);

  ctx.textAlign = "left";
  ctx.textBaseline = "middle";
  ctx.fillStyle = c.strong;
  ctx.font = `600 15px ${FONT}`;
  ctx.fillText(spec.title, 12, 18);
  ctx.font = `12px ${FONT}`;
  commentLines.forEach((line, i) => ctx.fillText(line, 12, 38 + i * 16));
  if (spec.cursor) {
    ctx.fillStyle = c.text;
    ctx.fillText(spec.cursor.text, 12, 38 + commentLines.length * 16);
  }

  ctx.save();
  ctx.translate(0, headH);
  const layout = paintChart(spec.painter, ctx, LOGICAL_W, chartH, c, series, domain, spec.bandLabel, spec.topStrip ?? null);
  ctx.globalAlpha = 1;
  ctx.setLineDash([]);
  if (layout && spec.cursor) {
    const x = Math.round(layout.xOf(spec.cursor.x)) + 0.5;
    ctx.strokeStyle = c.strong;
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(x, layout.plot.t);
    ctx.lineTo(x, layout.plot.t + layout.plot.h);
    ctx.stroke();
    for (const s of series) {
      const v = valueAt(s, spec.cursor.x, spec.axisKind);
      const p = v === null ? null : layout.point(s, spec.cursor.x, v);
      if (!p) continue;
      ctx.beginPath();
      ctx.arc(p[0], p[1], 3.5, 0, Math.PI * 2);
      ctx.fillStyle = seriesColor(c, s);
      ctx.fill();
    }
  }
  ctx.restore();

  const colW = (LOGICAL_W - 24) / cols;
  ctx.textBaseline = "middle";
  listed.forEach((s, i) => {
    const x = 12 + (i % cols) * colW;
    const y = headH + chartH + 12 + Math.floor(i / cols) * 17;
    ctx.save();
    applyStroke(ctx, c, { ...s, alpha: 1 });
    ctx.beginPath();
    ctx.moveTo(x + 2, y);
    ctx.lineTo(x + 24, y);
    ctx.stroke();
    ctx.restore();
    ctx.font = `11px ${FONT}`;
    ctx.fillStyle = c.strong;
    const v = spec.cursor ? valueAt(s, spec.cursor.x, spec.axisKind) : null;
    ctx.textAlign = "left";
    ctx.fillText(s.label, x + 32, y, colW - 110);
    if (spec.cursor) {
      ctx.textAlign = "right";
      ctx.fillText(v === null ? "–" : spec.cursor.value(v), x + colW - 16, y);
    }
  });

  ctx.font = `11px ${FONT}`;
  ctx.fillStyle = c.text;
  if (spec.legend && rest > 0) {
    ctx.textAlign = "left";
    ctx.fillText(spec.legend.more(rest), 12, headH + chartH + 12 + Math.ceil(listed.length / cols) * 17);
  }
  const footY = canvas.height / scale - 11;
  const leftFoot = [spec.date, spec.rangeText, spec.exportNote].filter(Boolean).join(" · ");
  if (leftFoot) {
    ctx.textAlign = "left";
    ctx.fillText(leftFoot, 12, footY, LOGICAL_W - 24 - (spec.watermark ? 64 : 0));
  }
  if (spec.watermark) {
    ctx.textAlign = "right";
    ctx.fillText("Aqulify", LOGICAL_W - 12, footY);
  }
  return canvas;
}

export function canvasToPng(canvas: HTMLCanvasElement): Promise<Blob> {
  return new Promise((resolve, reject) =>
    canvas.toBlob((b) => (b ? resolve(b) : reject(new Error("toBlob"))), "image/png")
  );
}
