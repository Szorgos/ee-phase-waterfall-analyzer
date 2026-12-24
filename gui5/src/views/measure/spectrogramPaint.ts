// Az idő–frekvencia kép leképezése és vászonrajza: balról jobbra a frekvencia (log), felülről lefelé az idő (a Mérés 2.
// rajza szerint; a tulajdonosnak ez a kép tetszett, 2026-12-24). A Spektrogram és a „Zaj vagy zengés” kisebb képe is ezt
// használja, ezért a zaj mindkettőn függőleges csík, a zengés lefelé nyúló nyelv. A bal és a jobb margó a közös grafikoné
// (`PAD`): azonos tartománnyal a frekvenciatengely egybeesik a kép fölött álló görbéével. Állapot nincs benne.

import { drawCells, drawHeatScaleRow, hatch, labelChip, outlinedPath, quietDash } from "@/components/chart/heatParts";
import { drawAxisTitles, PAD, uiColor, type ChartColors } from "@/components/chart/MeasureChart";
import { freqMinorTicks, freqTickLabel, niceTicks, tickLabel } from "@/components/chart/chartModel";
import { freqTicksForView } from "@/components/chart/chartZoom";
import { hasSilence, nearestIndex, type CellBounds, type SpectrogramCell } from "@/dsp/noiseRing";
import { heatColors, type HeatScale } from "@/theme/heatRamp";
import type { SpectrogramWindow } from "@/views/measure/spectrogramRange";
import type { AnalysisSpectrogramResult } from "@/ws/protocol";

/** A mérés előtti csend sávja a kép fölött, és a rés alatta. */
const SILENCE_H = 16;
const SILENCE_GAP = 6;
/** A színskála sora a kép fölött. */
const TOP = 20;
const FREQ_LABELS = [10, 20, 30, 50, 70, 100, 150, 200, 300, 500, 1000, 2000, 5000, 10000, 20000];

type Box = { x: number; y: number; w: number; h: number };

/** Egy listasor a képen: `noise` igaz: állandó zaj, különben zengő hang. */
export interface SpectrogramMark {
  hz: number;
  text: string;
  noise: boolean;
}

export interface SpectrogramLayout {
  plot: { l: number; t: number; w: number; h: number };
  /** A csend sávja; `null`: nincs ilyen adat. */
  silence: Box | null;
  /** Az idő helye a függőleges, a frekvenciáé a vízszintes tengelyen (képpont). */
  posT: (ms: number) => number;
  posF: (hz: number) => number;
  /** A tengelyek két vége: frekvencia (Hz) és idő (ms). */
  f: readonly [number, number];
  t: readonly [number, number];
  /** A látható cellák. */
  cells: CellBounds;
  cellAt: (px: number, py: number) => SpectrogramCell;
  center: (c: SpectrogramCell) => [number, number];
}

/** A rácspontok közül az első és az utolsó, ami a két szél közé esik; ha egy sem, a legközelebbi. */
function inside(xs: readonly number[], lo: number, hi: number, log = false): [number, number] {
  const eps = 1e-6 * Math.max(1, Math.abs(hi));
  const a = xs.findIndex((x) => x >= lo - eps);
  const b = xs.filter((x) => x <= hi + eps).length - 1;
  const near = nearestIndex(xs, lo, log);
  return a < 0 || b < a ? [near, near] : [a, b];
}

/**
 * A kép leképezése. `win`: a beállított tartomány; nélküle a kép az adat szélétől a széléig tart. A frekvenciatengely mindig a
 * beállított tartomány (így egyezik a fölötte álló görbével, akkor is, ha az új adat még nem jött meg); az idő legfeljebb az
 * adat végéig ér, és 0-tól indulva a hang előtti rész is látszik.
 */
export function layoutOf(s: AnalysisSpectrogramResult, w: number, h: number, win?: SpectrogramWindow): SpectrogramLayout {
  const top = TOP + (hasSilence(s) ? SILENCE_H + SILENCE_GAP : 0);
  const plot = { l: PAD.l, t: top, w: Math.max(1, w - PAD.l - PAD.r), h: Math.max(1, h - top - PAD.b) };
  const tLast = s.t_ms[s.t_ms.length - 1]!;
  const t0 = win && win.t[0] > 0 ? win.t[0] : s.t_ms[0]!;
  const t1 = !win ? tLast : tLast > t0 ? Math.min(win.t[1], tLast) : win.t[1];
  const [fLo, fHi] = win?.x ?? [s.f[0]!, s.f[s.f.length - 1]!];
  const f0 = Math.log(fLo);
  const f1 = Math.log(fHi);
  const cells: CellBounds = { t: inside(s.t_ms, t0, t1), f: inside(s.f, fLo, fHi, true) };
  const silence = top > TOP ? { x: plot.l, y: TOP, w: plot.w, h: SILENCE_H } : null;
  const posT = (ms: number) => plot.t + ((ms - t0) / (t1 - t0)) * plot.h;
  const posF = (hz: number) => plot.l + ((Math.log(hz) - f0) / (f1 - f0)) * plot.w;
  const at = (i: number, [a, b]: readonly [number, number]) => Math.max(a, Math.min(b, i));
  return {
    plot,
    silence,
    posT,
    posF,
    f: [fLo, fHi],
    t: [t0, t1],
    cells,
    cellAt: (px, py) => {
      const x = Math.max(0, Math.min(1, (px - plot.l) / plot.w));
      const y = Math.max(0, Math.min(1, (py - plot.t) / plot.h));
      const inStrip = silence !== null && py < plot.t - SILENCE_GAP / 2;
      return {
        ti: inStrip ? -1 : at(nearestIndex(s.t_ms, t0 + y * (t1 - t0)), cells.t),
        fi: at(nearestIndex(s.f, Math.exp(f0 + x * (f1 - f0)), true), cells.f),
      };
    },
    center: (c) => [posF(s.f[c.fi]!), c.ti < 0 && silence ? silence.y + silence.h / 2 : posT(s.t_ms[Math.max(0, c.ti)]!)],
  };
}

export interface SpectrogramPaintOptions {
  marks: readonly SpectrogramMark[];
  scale: HeatScale;
  /** A beállított tartomány; nélküle az egész adat látszik, 60 dB-es színskálával. */
  win?: SpectrogramWindow;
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
  opt: SpectrogramPaintOptions
): SpectrogramLayout {
  const L = layoutOf(s, w, h, opt.win);
  const { plot, silence } = L;
  const { t } = opt;
  const lut = heatColors(opt.scale, c);
  const muted = uiColor(c, "--ink-muted");
  const nf = s.f.length;
  const [fLo, fHi] = L.f;
  const [t0, t1] = L.t;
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
  // A cellák közepe a rácsponton van, ezért a kép fél cellával túlnyúlik a két szélső ponton (a keret levágja). A beállított
  // tartományon kívüli részt is a keret vágja le.
  const span = (a: number, b: number, half: number) => ({ from: Math.min(a, b) - half, size: Math.abs(b - a) + 2 * half });
  const spanF = span(L.posF(s.f[0]!), L.posF(s.f[nf - 1]!), Math.abs(L.posF(s.f[1]!) - L.posF(s.f[0]!)) / 2);
  const halfT = Math.abs(L.posT(s.t_ms[1]!) - L.posT(s.t_ms[0]!)) / 2;
  // Egy időszakasz (from..to sorok) simított képe. A megérkezés előtti és utáni rész külön kép, külön vágva: a kettő
  // közötti átmenet a hang elé mosná a hangot.
  const part = (from: number, to: number, a: number, b: number) => {
    if (to < from) return;
    const st = span(L.posT(s.t_ms[from]!), L.posT(s.t_ms[to]!), halfT);
    const y0 = Math.max(plot.t, L.posT(a));
    const y1 = Math.min(low, L.posT(b));
    if (y1 <= y0) return;
    clip({ x: plot.l, y: y0, w: plot.w, h: y1 - y0 }, () =>
      drawCells(ctx, nf, to - from + 1, (k, i) => s.db[to - i]![k], lut, { x: spanF.from, y: st.from, w: spanF.size, h: st.size }, opt.win?.y)
    );
  };
  const firstHeard = s.t_ms.filter((ms) => ms < 0).length;
  part(0, firstHeard - 1, s.t_ms[0]!, 0);
  part(firstHeard, s.t_ms.length - 1, 0, s.t_ms[s.t_ms.length - 1]!);
  // A hang előtti rész csak akkor látszik, ha a kép az elejétől indul
  const nPre = t0 < 0 ? firstHeard : 0;

  // „Nem dönthető el”: a mélytől összefüggő null a megérkezés előtt, illetve a csend sávjában
  const unknownEdge = (row: ReadonlyArray<number | null> | undefined): number | null => {
    if (!row || typeof row[0] === "number") return null;
    const k = row.findIndex((v) => typeof v === "number");
    const x = k < 0 ? L.posF(fHi) : (L.posF(s.f[k - 1]!) + L.posF(s.f[k]!)) / 2;
    return x > plot.l ? Math.min(x, right) : null;
  };
  const f0 = L.posF(fLo);
  const zero = L.posT(0);
  const pre = nPre > 0 ? unknownEdge(s.db[0]) : null;
  if (pre !== null) hatch(ctx, f0, plot.t, pre - f0, zero - plot.t, muted);
  if (silence) {
    clip(silence, () => drawCells(ctx, nf, 1, (k) => s.noise_db![k], lut, { x: spanF.from, y: silence.y, w: spanF.size, h: silence.h }, opt.win?.y));
    const e = unknownEdge(s.noise_db);
    if (e !== null) hatch(ctx, f0, silence.y, e - f0, silence.h, muted);
  }

  // Tengelyek, és halvány frekvenciarács a képen is, hogy a csíkok helye leolvasható legyen
  const inF = (f: number) => f >= fLo * 0.999 && f <= fHi * 1.001;
  const common = FREQ_LABELS.filter(inF).map((f) => ({ value: f, label: freqTickLabel(f) }));
  const ticks = common.length >= 3 ? common : freqTicksForView(fLo, fHi, true);
  const labels = ticks.map((k) => k.value);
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
  ctx.font = "10px monospace";
  ctx.fillStyle = c.text;
  ctx.strokeStyle = c.grid;
  ctx.lineWidth = 1;
  ctx.setLineDash([]);
  const tick = (x0: number, y0: number, x1: number, y1: number) => {
    ctx.beginPath();
    ctx.moveTo(x0, y0);
    ctx.lineTo(x1, y1);
    ctx.stroke();
  };
  ctx.textAlign = "center";
  ctx.textBaseline = "top";
  let last = -Infinity;
  for (const { value, label } of ticks) {
    const x = L.posF(value);
    if (x - last < 30) continue;
    last = x;
    tick(Math.round(x) + 0.5, low, Math.round(x) + 0.5, low + 4);
    ctx.fillText(label, x, low + 5);
  }
  ctx.textAlign = "right";
  ctx.textBaseline = "middle";
  const tt = niceTicks(t0, t1, Math.max(3, Math.floor(plot.h / 42)));
  for (const v of tt.ticks) {
    const y = L.posT(v);
    tick(PAD.l - 4, Math.round(y) + 0.5, PAD.l, Math.round(y) + 0.5);
    ctx.fillText(tickLabel(v, tt.step), PAD.l - 6, y);
  }
  drawAxisTitles(ctx, c, w, h, t("chart.axis.freq"), t("chart.axis.time"));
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
            const x = L.posF(s.f[k]!);
            const y = L.posT(ms);
            if (pen) ctx.lineTo(x, y);
            else ctx.moveTo(x, y);
          }
          pen = ms !== null;
        });
      })
    );
  }

  // Feliratok: a vonalak után rajzoljuk őket, hogy egy vonal se húzza át a szöveget; a helyüket előre foglaljuk
  const placed: Array<{ a: number; b: number; y: number }> = [];
  const chips: Array<() => void> = [];
  const chip = (text: string, x: number, y: number, align: "right" | "center", half: number) => {
    placed.push(align === "right" ? { a: x - 2 * half, b: x, y } : { a: x - half, b: x + half, y });
    chips.push(() => labelChip(ctx, c, text, x, y, align));
  };
  const halfOf = (text: string) => {
    ctx.font = "11px Inter, system-ui, sans-serif";
    return ctx.measureText(text).width / 2 + 5;
  };

  // A megérkezés vonala és a szakaszok neve, jobbra: balra a mély hangok zengése és a „hol a legerősebb” vonal lenne alattuk
  const named = (key: string, x: number, y: number) => chip(t(key), x, y, "right", halfOf(t(key)));
  if (silence) named("noise.spec.silence", right - 3, silence.y + silence.h / 2);
  if (nPre > 0) {
    outlinedPath(ctx, c, 1.5, [], () => {
      ctx.moveTo(plot.l, zero);
      ctx.lineTo(right, zero);
    });
    if (zero - plot.t > 18) named("noise.spec.before", right - 4, (plot.t + zero) / 2);
    named("noise.spec.arrival", right - 4, zero + 11);
  }

  // A listák sorai a képen. A zengő hang: halk, szaggatott vonal végig, a tetején a frekvenciája, ezért először az foglal
  // helyet. Az állandó zaj: a felirat szóval is megmondja, mi az, így szín nélkül is látszik, melyik csík mi. Ami nem fér ki,
  // kimarad (a kurzornál és a „Zaj vagy zengés” listájában úgyis ott van).
  for (const m of [...opt.marks].sort((a, b) => Number(a.noise) - Number(b.noise))) {
    if (!inF(m.hz)) continue;
    const p = L.posF(m.hz);
    const half = halfOf(m.text);
    const x = Math.max(plot.l + half, Math.min(right - half, p));
    const y = [0, 1, 2, 3].map((row) => plot.t + 11 + row * 17).find((v) => !placed.some((o) => Math.abs(o.y - v) < 15 && x + half > o.a && x - half < o.b));
    if (y === undefined) continue;
    chip(m.text, x, y, "center", half);
    if (!m.noise) quietDash(ctx, c, p, y + 7, low);
    else
      outlinedPath(ctx, c, 1.5, [], () => {
        ctx.moveTo(p, y + 7);
        ctx.lineTo(p, y + 15);
      });
  }
  chips.forEach((draw) => draw());

  drawHeatScaleRow(ctx, lut, c, right, TOP / 2 - 1, opt.win?.y);
  return L;
}
