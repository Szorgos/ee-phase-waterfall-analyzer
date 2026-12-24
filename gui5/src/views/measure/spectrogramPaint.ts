// Az idő–frekvencia kép leképezése és vászonrajza, mindkét állásban (fekvő idő vagy fekvő frekvencia). Állapot nincs benne.

import { drawCells, drawHeatScale, hatch, HEAT_SCALE_W, labelChip, outlinedPath } from "@/components/chart/heatParts";
import { drawAxisTitles, PAD, uiColor, type ChartColors } from "@/components/chart/MeasureChart";
import { freqMinorTicks, freqTickLabel, niceTicks, tickLabel } from "@/components/chart/chartModel";
import { hasSilence, nearestIndex, type SpectrogramAxis, type SpectrogramCell } from "@/dsp/noiseRing";
import { heatColors, type HeatScale } from "@/theme/heatRamp";
import type { AnalysisSpectrogramResult } from "@/ws/protocol";

/** A mérés előtti csend sávja (a kép bal, illetve alsó szélén) és a rés utána. */
const SILENCE = { time: 30, freq: 16 } as const;
const SILENCE_GAP = { time: 8, freq: 6 } as const;
/** A kép fölötti hely: fekvő időnél a szakaszok neve, fekvő frekvenciánál csak a skála „dB” felirata. */
const TOP = { time: 26, freq: 18 } as const;
const FREQ_LABELS = [10, 20, 30, 50, 70, 100, 150, 200, 300, 500, 1000, 2000, 5000, 10000, 20000];

type Box = { x: number; y: number; w: number; h: number };

/** Egy listasor (zengés vagy zaj) felirata a képen. */
export interface SpectrogramMark {
  hz: number;
  text: string;
  noise: boolean;
}

export interface SpectrogramLayout {
  plot: { l: number; t: number; w: number; h: number };
  /** A csend sávja; `null`: nincs ilyen adat. */
  silence: Box | null;
  /** Az idő, illetve a frekvencia helye a saját tengelyén (képpont). */
  posT: (ms: number) => number;
  posF: (hz: number) => number;
  cellAt: (px: number, py: number) => SpectrogramCell;
  center: (c: SpectrogramCell) => [number, number];
}

export function layoutOf(s: AnalysisSpectrogramResult, w: number, h: number, axis: SpectrogramAxis): SpectrogramLayout {
  const extra = hasSilence(s) ? SILENCE[axis] + SILENCE_GAP[axis] : 0;
  const lie = axis === "time";
  const l = PAD.l + (lie ? extra : 0);
  const plot = { l, t: TOP[axis], w: Math.max(1, w - l - HEAT_SCALE_W), h: Math.max(1, h - TOP[axis] - PAD.b - (lie ? 0 : extra)) };
  const t0 = s.t_ms[0]!;
  const t1 = s.t_ms[s.t_ms.length - 1]!;
  const f0 = Math.log(s.f[0]!);
  const f1 = Math.log(s.f[s.f.length - 1]!);
  const across = (u: number) => plot.l + u * plot.w;
  const up = (u: number) => plot.t + (1 - u) * plot.h;
  const silence = !extra
    ? null
    : lie
      ? { x: PAD.l, y: plot.t, w: SILENCE.time, h: plot.h }
      : { x: plot.l, y: plot.t + plot.h + SILENCE_GAP.freq, w: plot.w, h: SILENCE.freq };
  const posT = (ms: number) => (lie ? across : up)((ms - t0) / (t1 - t0));
  const posF = (hz: number) => (lie ? up : across)((Math.log(hz) - f0) / (f1 - f0));
  return {
    plot,
    silence,
    posT,
    posF,
    cellAt: (px, py) => {
      const x = Math.max(0, Math.min(1, (px - plot.l) / plot.w));
      const y = Math.max(0, Math.min(1, 1 - (py - plot.t) / plot.h));
      const fi = nearestIndex(s.f, Math.exp(f0 + (lie ? y : x) * (f1 - f0)), true);
      const inStrip = silence !== null && (lie ? px < plot.l - SILENCE_GAP.time / 2 : py > plot.t + plot.h + SILENCE_GAP.freq / 2);
      return { ti: inStrip ? -1 : nearestIndex(s.t_ms, t0 + (lie ? x : y) * (t1 - t0)), fi };
    },
    center: (c) => {
      const f = posF(s.f[c.fi]!);
      const t = c.ti < 0 && silence ? (lie ? silence.x + silence.w / 2 : silence.y + silence.h / 2) : posT(s.t_ms[Math.max(0, c.ti)]!);
      return lie ? [t, f] : [f, t];
    },
  };
}

export interface SpectrogramPaintOptions {
  marks: readonly SpectrogramMark[];
  scale: HeatScale;
  /** A „hol a legerősebb” vonal pontjai frekvenciánként (ms); `null`: nincs vonal. */
  peaks: ReadonlyArray<number | null> | null;
  t: (key: string) => string;
}

export function paintSpectrogram(
  ctx: CanvasRenderingContext2D,
  s: AnalysisSpectrogramResult,
  w: number,
  h: number,
  c: ChartColors,
  axis: SpectrogramAxis,
  opt: SpectrogramPaintOptions
): SpectrogramLayout {
  const L = layoutOf(s, w, h, axis);
  const { plot, silence } = L;
  const { t } = opt;
  const lie = axis === "time";
  const lut = heatColors(opt.scale, c);
  const muted = uiColor(c, "--ink-muted");
  const nf = s.f.length;
  const fLo = s.f[0]!;
  const fHi = s.f[nf - 1]!;
  const tLast = s.t_ms[s.t_ms.length - 1]!;
  const right = plot.l + plot.w;
  const low = plot.t + plot.h;
  ctx.fillStyle = c.bg;
  ctx.fillRect(0, 0, w, h);

  const clip = (r: Box, draw: () => void) => {
    ctx.save();
    ctx.beginPath();
    ctx.rect(r.x, r.y, r.w, r.h);
    ctx.clip();
    draw();
    ctx.restore();
  };
  // A cellák közepe a rácsponton van, ezért a kép fél cellával túlnyúlik a két szélső ponton (a keret levágja)
  const span = (a: number, b: number, half: number) => ({ from: Math.min(a, b) - half, size: Math.abs(b - a) + 2 * half });
  const spanF = span(L.posF(fLo), L.posF(fHi), Math.abs(L.posF(s.f[1]!) - L.posF(fLo)) / 2);
  const halfT = Math.abs(L.posT(s.t_ms[1]!) - L.posT(s.t_ms[0]!)) / 2;
  // Egy időszakasz (from..to sorok) simított képe. A megérkezés előtti és utáni rész külön kép, külön vágva: a kettő
  // közötti átmenet a hang elé mosná a hangot.
  const part = (from: number, to: number, a: number, b: number) => {
    if (to < from) return;
    const st = span(L.posT(s.t_ms[from]!), L.posT(s.t_ms[to]!), halfT);
    const p = Math.min(L.posT(a), L.posT(b));
    const size = Math.abs(L.posT(b) - L.posT(a));
    clip(lie ? { x: p, y: plot.t, w: size, h: plot.h } : { x: plot.l, y: p, w: plot.w, h: size }, () => {
      if (lie) drawCells(ctx, to - from + 1, nf, (i, k) => s.db[from + i]![k], lut, { x: st.from, y: spanF.from, w: st.size, h: spanF.size });
      else drawCells(ctx, nf, to - from + 1, (k, i) => s.db[from + i]![k], lut, { x: spanF.from, y: st.from, w: spanF.size, h: st.size });
    });
  };
  const nPre = s.t_ms.filter((ms) => ms < 0).length;
  part(0, nPre - 1, s.t_ms[0]!, 0);
  part(nPre, s.t_ms.length - 1, 0, tLast);

  // „Nem dönthető el”: a mélytől összefüggő null a megérkezés előtt, illetve a csend sávjában
  const unknownEdge = (row: ReadonlyArray<number | null> | undefined): number | null => {
    if (!row || typeof row[0] === "number") return null;
    const k = row.findIndex((v) => typeof v === "number");
    return k < 0 ? L.posF(fHi) : (L.posF(s.f[k - 1]!) + L.posF(s.f[k]!)) / 2;
  };
  const f0 = L.posF(fLo);
  const zero = L.posT(0);
  const pre = nPre > 0 ? unknownEdge(s.db[0]) : null;
  if (pre !== null) {
    if (lie) hatch(ctx, plot.l, pre, zero - plot.l, f0 - pre, muted);
    else hatch(ctx, f0, zero, pre - f0, low - zero, muted);
  }
  if (silence) {
    clip(silence, () => {
      if (lie) drawCells(ctx, 1, nf, (_i, k) => s.noise_db![k], lut, { x: silence.x, y: spanF.from, w: silence.w, h: spanF.size });
      else drawCells(ctx, nf, 1, (k) => s.noise_db![k], lut, { x: spanF.from, y: silence.y, w: spanF.size, h: silence.h });
    });
    const e = unknownEdge(s.noise_db);
    if (e !== null) {
      if (lie) hatch(ctx, silence.x, e, silence.w, f0 - e, muted);
      else hatch(ctx, f0, silence.y, e - f0, silence.h, muted);
    }
  }

  // Tengelyek. Fekvő frekvenciánál halvány frekvenciarács a képen is, hogy a csíkok helye leolvasható legyen
  const inF = (f: number) => f >= fLo * 0.999 && f <= fHi * 1.001;
  const labels = FREQ_LABELS.filter(inF);
  if (!lie) {
    ctx.save();
    ctx.setLineDash([]);
    ctx.lineWidth = 1;
    ctx.strokeStyle = c.strong;
    for (const [alpha, fs] of [
      [0.16, labels],
      [0.07, freqMinorTicks(fLo, fHi, labels)],
    ] as const) {
      ctx.globalAlpha = alpha;
      ctx.beginPath();
      for (const f of fs) {
        const x = Math.round(L.posF(f)) + 0.5;
        ctx.moveTo(x, plot.t);
        ctx.lineTo(x, low);
      }
      ctx.stroke();
    }
    ctx.restore();
  }
  ctx.font = "10px monospace";
  ctx.fillStyle = c.text;
  ctx.strokeStyle = c.grid;
  ctx.lineWidth = 1;
  ctx.setLineDash([]);
  const bottom = silence && !lie ? silence.y + silence.h : low;
  const tick = (x0: number, y0: number, x1: number, y1: number) => {
    ctx.beginPath();
    ctx.moveTo(x0, y0);
    ctx.lineTo(x1, y1);
    ctx.stroke();
  };
  const tickX = (p: number, text: string) => {
    ctx.textAlign = "center";
    ctx.textBaseline = "top";
    tick(Math.round(p) + 0.5, bottom, Math.round(p) + 0.5, bottom + 4);
    ctx.fillText(text, p, bottom + 5);
  };
  const tickY = (p: number, text: string) => {
    ctx.textAlign = "right";
    ctx.textBaseline = "middle";
    tick(PAD.l - 4, Math.round(p) + 0.5, PAD.l, Math.round(p) + 0.5);
    ctx.fillText(text, PAD.l - 6, p);
  };
  const tt = niceTicks(s.t_ms[0]!, tLast, Math.max(3, Math.floor(lie ? plot.w / 90 : plot.h / 42)));
  for (const v of tt.ticks) (lie ? tickX : tickY)(L.posT(v), tickLabel(v, tt.step));
  let last = lie ? Infinity : -Infinity;
  for (const f of labels) {
    const p = L.posF(f);
    if (lie ? last - p < 13 : p - last < 30) continue;
    last = p;
    (lie ? tickY : tickX)(p, freqTickLabel(f));
  }
  const time = t("chart.axis.time");
  const freq = t("chart.axis.freq");
  drawAxisTitles(ctx, c, w, h, lie ? time : freq, lie ? freq : time);
  ctx.strokeStyle = c.grid;
  ctx.strokeRect(plot.l + 0.5, plot.t + 0.5, plot.w - 1, plot.h - 1);
  if (silence) ctx.strokeRect(silence.x + 0.5, silence.y + 0.5, silence.w - 1, silence.h - 1);

  if (opt.peaks) {
    const pts = opt.peaks;
    clip({ x: plot.l, y: plot.t, w: plot.w, h: plot.h }, () =>
      outlinedPath(ctx, c, 2, [6, 4], () => {
        let pen = false;
        pts.forEach((ms, k) => {
          if (ms !== null) {
            const [x, y] = lie ? [L.posT(ms), L.posF(s.f[k]!)] : [L.posF(s.f[k]!), L.posT(ms)];
            if (pen) ctx.lineTo(x, y);
            else ctx.moveTo(x, y);
          }
          pen = ms !== null;
        });
      })
    );
  }

  // A megérkezés vonala és a szakaszok neve
  if (lie) {
    ctx.font = "10px Inter, system-ui, sans-serif";
    ctx.textBaseline = "alphabetic";
    ctx.fillStyle = c.text;
    ctx.textAlign = "center";
    if (silence) ctx.fillText(t("noise.spec.silenceShort"), silence.x + silence.w / 2, plot.t - 6);
    if (nPre > 0) {
      const before = t("noise.spec.before");
      if (ctx.measureText(before).width < zero - plot.l - 6) ctx.fillText(before, (plot.l + zero) / 2, plot.t - 6);
      outlinedPath(ctx, c, 2, [], () => {
        ctx.moveTo(zero, plot.t - 4);
        ctx.lineTo(zero, low);
      });
      ctx.fillStyle = c.strong;
      ctx.textAlign = "left";
      ctx.fillText(t("noise.spec.arrival"), zero + 5, plot.t - 6);
    }
  } else {
    // Jobbra, a magas hangoknál: balra a mély hangok zengése és a „hol a legerősebb” vonal lenne alattuk
    if (silence) labelChip(ctx, c, t("noise.spec.silence"), right - 3, silence.y + silence.h / 2, "right");
    if (nPre > 0) {
      outlinedPath(ctx, c, 1.5, [], () => {
        ctx.moveTo(plot.l, zero);
        ctx.lineTo(right, zero);
      });
      labelChip(ctx, c, t("noise.spec.arrival"), right - 4, zero - 10, "right");
      if (low - zero > 18) labelChip(ctx, c, t("noise.spec.before"), right - 4, (zero + low) / 2, "right");
    }
  }

  // A listák sorai a képen, felirattal: így szín nélkül is látszik, melyik csík mi. Ami nem fér ki, kimarad (a kurzornál és
  // a „Zaj vagy zengés” listájában úgyis ott van).
  const pointer = (noise: boolean, x0: number, y0: number, x1: number, y1: number) => {
    ctx.save();
    ctx.strokeStyle = c.strong;
    ctx.lineWidth = 1.5;
    ctx.setLineDash(noise ? [3, 2] : []);
    tick(x0, y0, x1, y1);
    ctx.restore();
  };
  const taken: Array<{ a: number; b: number; row: number }> = [];
  const chips: Array<() => void> = []; // a feliratok a mutatóvonalak után, hogy a vonal ne húzza át a szomszédot
  for (const m of opt.marks) {
    if (!inF(m.hz)) continue;
    const p = L.posF(m.hz);
    if (lie) {
      if (taken.some((v) => Math.abs(v.a - p) < 14)) continue;
      taken.push({ a: p, b: p, row: 0 });
      labelChip(ctx, c, m.text, right - 16, p, "right");
      pointer(m.noise, right - 14, p, right - 2, p);
    } else {
      ctx.font = "11px Inter, system-ui, sans-serif";
      const half = ctx.measureText(m.text).width / 2 + 5;
      const x = Math.max(plot.l + half, Math.min(right - half, p));
      const row = [0, 1, 2].find((r) => !taken.some((v) => v.row === r && x + half > v.a && x - half < v.b));
      if (row === undefined) continue;
      taken.push({ a: x - half, b: x + half, row });
      const y = plot.t + 14 + row * 17;
      pointer(m.noise, p, y + 7, p, plot.t + 14 + 3 * 17);
      chips.push(() => labelChip(ctx, c, m.text, x, y, "center"));
    }
  }

  chips.forEach((draw) => draw());

  drawHeatScale(ctx, lut, c, w - HEAT_SCALE_W + 14, plot.t, plot.h);
  return L;
}
