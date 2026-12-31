/**
 * Közös célsáv-rajzoló réteg canvas alapú grafikonokhoz (EQ-vászon J4 és Összevetés J5).
 *
 * Szabályok (DESIGN.md 2.0 R20 + alterv 2. és 7. pont):
 * - Legfeljebb 3 sáv rajzolódik (a 4. és további sávok figyelmen kívül maradnak).
 * - Semleges `--ink-muted` kitöltés/vonal: soha nem használ `--ok` (zöld) vagy `--danger` (piros) színt.
 * - Csak az aktív sáv kitöltött; a nem aktív sávok csak körvonalat és szaggatott középvonalat kapnak.
 * - Különböző szaggatási minták: 1. `[12, 4]`, 2. `[6, 3]`, 3. `[2, 3]` (nem ütközik a J3 és a split mintájával).
 * - A kilépés-kitöltés (`drawExpectedExcursion`) a várható görbe `--series-*` színével, halványan rajzol.
 */
import { MAX_TARGET_BANDS } from "@/dsp/eqTargetOverlay";

/** A legfeljebb 3 célsáv középvonalának szaggatási mintái (alterv 7. pont). */
export const TARGET_BAND_DASHES: readonly (readonly number[])[] = [
  [12, 4],
  [6, 3],
  [2, 3],
];

export interface PlotRect {
  x: number;
  y: number;
  w: number;
  h: number;
}

export interface DrawableTargetBand {
  id: string;
  freq: readonly number[];
  lo: readonly number[];
  center: readonly number[];
  hi: readonly number[];
  active: boolean;
}

export interface TargetBandTokens {
  /** A téma `--ink-muted` tokenjének kiolvasott színe. */
  inkMuted: string;
  /** Sötét vagy világos téma (a kitöltés átlátszóságának finomhangolásához). */
  isDark?: boolean;
  /** Az aktív cél színe (`--series-4`): folytonos középvonal és halvány kitöltés. Nélküle semleges, szaggatott. */
  active?: string;
  /** Fejhallgató-mérés mellett az aktív cél vastag, áttetsző vonal, kitöltés nélkül. */
  thick?: boolean;
}

export interface DrawTargetBandsInput {
  ctx: CanvasRenderingContext2D;
  plot: PlotRect;
  freqToX: (f: number) => number;
  dbToY: (db: number) => number;
  bands: readonly DrawableTargetBand[];
  tokens: TargetBandTokens;
  /** Opcionális felső frekvenciakorlát (pl. Nyquist = sr / 2). */
  maxFreqHz?: number;
}

/**
 * Legfeljebb 3 célsáv kirajzolása a megadott canvas-kontextusra (saját `save`/`clip`/`restore` blokkban).
 * @returns a ténylegesen kirajzolt sávok száma (0..3).
 */
export function drawTargetBands(input: DrawTargetBandsInput): number {
  const { ctx, plot, freqToX, dbToY, tokens, maxFreqHz } = input;
  const list = input.bands.slice(0, MAX_TARGET_BANDS);
  if (list.length === 0) return 0;

  const fillAlpha = tokens.isDark === false ? 0.12 : 0.14;
  let drawn = 0;

  ctx.save();
  ctx.beginPath();
  ctx.rect(plot.x, plot.y, plot.w, plot.h);
  ctx.clip();

  // Előbb a nem aktívak, végül az aktív sáv kerül fölülre, de a szaggatás-index a sáv eredeti sorszáma
  const ordered = list
    .map((band, idx) => ({ band, idx }))
    .sort((a, b) => Number(a.band.active) - Number(b.band.active));

  for (const { band, idx } of ordered) {
    const pts: Array<{ x: number; yLo: number; yC: number; yHi: number }> = [];
    const n = Math.min(band.freq.length, band.lo.length, band.center.length, band.hi.length);
    for (let i = 0; i < n; i++) {
      const f = band.freq[i]!;
      if (maxFreqHz !== undefined && f > maxFreqHz) break;
      const x = freqToX(f);
      const yLo = dbToY(band.lo[i]!);
      const yC = dbToY(band.center[i]!);
      const yHi = dbToY(band.hi[i]!);
      if (Number.isFinite(x) && Number.isFinite(yLo) && Number.isFinite(yC) && Number.isFinite(yHi)) {
        pts.push({ x, yLo, yC, yHi });
      }
    }
    if (pts.length < 2) continue;

    const activeColor = band.active ? tokens.active : undefined;
    const dash = TARGET_BAND_DASHES[idx] ?? TARGET_BAND_DASHES[0]!;

    // 1. Kitöltés kizárólag az aktív sávnál (R20: semleges --ink-muted, kis átlátszósággal)
    const thick = Boolean(activeColor && tokens.thick);
    if (band.active && !thick) {
      ctx.save();
      ctx.beginPath();
      ctx.moveTo(pts[0]!.x, pts[0]!.yHi);
      for (let i = 1; i < pts.length; i++) ctx.lineTo(pts[i]!.x, pts[i]!.yHi);
      for (let i = pts.length - 1; i >= 0; i--) ctx.lineTo(pts[i]!.x, pts[i]!.yLo);
      ctx.closePath();
      ctx.fillStyle = activeColor ?? tokens.inkMuted;
      ctx.globalAlpha = fillAlpha;
      ctx.fill();
      ctx.restore();
    }

    // 2. Sáv határai (`hi` és `lo`)
    ctx.save();
    ctx.strokeStyle = activeColor ?? tokens.inkMuted;
    ctx.lineWidth = 1;
    ctx.globalAlpha = activeColor ? 0.16 : band.active ? 0.34 : 0.28;
    ctx.setLineDash(band.active ? [] : [...dash]);

    ctx.beginPath();
    ctx.moveTo(pts[0]!.x, pts[0]!.yHi);
    for (let i = 1; i < pts.length; i++) ctx.lineTo(pts[i]!.x, pts[i]!.yHi);
    ctx.stroke();

    ctx.beginPath();
    ctx.moveTo(pts[0]!.x, pts[0]!.yLo);
    for (let i = 1; i < pts.length; i++) ctx.lineTo(pts[i]!.x, pts[i]!.yLo);
    ctx.stroke();
    ctx.restore();

    // 3. Szaggatott középvonal (minden sávnál eltérő mintával)
    ctx.save();
    ctx.strokeStyle = activeColor ?? tokens.inkMuted;
    ctx.lineWidth = thick ? 7 : activeColor ? 1.9 : band.active ? 1.6 : 1.3;
    ctx.globalAlpha = thick ? 0.6 : activeColor ? 1 : band.active ? 0.85 : 0.62;
    ctx.setLineDash(activeColor ? [] : [...dash]);
    ctx.beginPath();
    ctx.moveTo(pts[0]!.x, pts[0]!.yC);
    for (let i = 1; i < pts.length; i++) ctx.lineTo(pts[i]!.x, pts[i]!.yC);
    ctx.stroke();
    ctx.restore();

    drawn++;
  }

  ctx.restore();
  return drawn;
}

export interface DrawExcursionInput {
  ctx: CanvasRenderingContext2D;
  plot: PlotRect;
  freqToX: (f: number) => number;
  dbToY: (db: number) => number;
  freq: readonly number[];
  expectedDb: readonly number[];
  lo: readonly number[];
  hi: readonly number[];
  /** A várható görbe színe (`--series-*`, soha nem `--ok` vagy `--danger`). */
  curveColor: string;
  maxFreqHz?: number;
}

/**
 * Az aktív célsávból kilépő szakaszok halvány kitöltése a várható görbe színével (R20: nincs zöld és piros).
 * Pontos szakasz-metszésponttal, hogy a kitöltés a sáv szélénél záródjon.
 */
export function drawExpectedExcursion(input: DrawExcursionInput): number {
  const { ctx, plot, freqToX, dbToY, freq, expectedDb, lo, hi, curveColor, maxFreqHz } = input;
  const n = Math.min(freq.length, expectedDb.length, lo.length, hi.length);
  if (n < 2) return 0;

  let segments = 0;

  ctx.save();
  ctx.beginPath();
  ctx.rect(plot.x, plot.y, plot.w, plot.h);
  ctx.clip();
  ctx.fillStyle = curveColor;
  ctx.globalAlpha = 0.2;

  const drawSide = (side: "above" | "below") => {
    let polyCurve: Array<[number, number]> = [];
    let polyBound: Array<[number, number]> = [];

    const flush = () => {
      if (polyCurve.length >= 2) {
        ctx.beginPath();
        ctx.moveTo(polyCurve[0]![0], polyCurve[0]![1]);
        for (let k = 1; k < polyCurve.length; k++) ctx.lineTo(polyCurve[k]![0], polyCurve[k]![1]);
        for (let k = polyBound.length - 1; k >= 0; k--) ctx.lineTo(polyBound[k]![0], polyBound[k]![1]);
        ctx.closePath();
        ctx.fill();
        segments++;
      }
      polyCurve = [];
      polyBound = [];
    };

    const diffAt = (i: number) =>
      side === "above" ? expectedDb[i]! - hi[i]! : lo[i]! - expectedDb[i]!;
    const boundAt = (i: number) => (side === "above" ? hi[i]! : lo[i]!);

    let prevI = -1;
    for (let i = 0; i < n; i++) {
      const f = freq[i]!;
      if (maxFreqHz !== undefined && f > maxFreqHz) break;
      const x = freqToX(f);
      const yV = dbToY(expectedDb[i]!);
      const yB = dbToY(boundAt(i));
      const d = diffAt(i);
      const out = d > 0;

      if (prevI >= 0) {
        const dPrev = diffAt(prevI);
        const outPrev = dPrev > 0;
        if (out !== outPrev) {
          const xPrev = freqToX(freq[prevI]!);
          const yBPrev = dbToY(boundAt(prevI));
          const t = dPrev / (dPrev - d);
          const xCross = xPrev + (x - xPrev) * t;
          const yCross = yBPrev + (yB - yBPrev) * t;
          if (out) {
            polyCurve = [[xCross, yCross]];
            polyBound = [[xCross, yCross]];
          } else {
            polyCurve.push([xCross, yCross]);
            polyBound.push([xCross, yCross]);
            flush();
          }
        }
      }

      if (out) {
        polyCurve.push([x, yV]);
        polyBound.push([x, yB]);
      }
      prevI = i;
    }
    flush();
  };

  drawSide("above");
  drawSide("below");
  ctx.restore();
  return segments;
}
