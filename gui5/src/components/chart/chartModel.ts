// A közös mérési grafikon (MeasureChart) adatmodellje és tiszta segédfüggvényei (DESIGN.md 12. pont, R20).
// Rajzolás nincs benne: a kurzorérték, a tengelyosztás, a formázás, a táblázat és az export innen számol, így a
// jelmagyarázat, a táblázat és a vászon ugyanazt az értéket mutatja.

import type { SeriesKind, SeriesPaint } from "@/theme/chartSeries";

/** Vízszintes tengely: logaritmikus frekvencia (Hz) vagy lineáris idő (ms). */
export type XAxisKind = "logFreq" | "linTime";

/** Egy görbe. A szín a pont sorszámából (`colorIndex` → `--series-N`), a vonalminta a fajtából (`kind`). */
export interface ChartSeries {
  /** Állandó azonosító a grafikonon belül (a láthatóság ehhez tárolódik, pl. „measured”, „min”). */
  id: string;
  /** Név a jelmagyarázatban: „pont · csatorna · görbe”. */
  label: string;
  /** A mérési pont sorszáma (0-tól); ebből jön a `--series-N` szín. */
  colorIndex: number;
  kind: SeriesKind;
  /** Vízszintes értékek (Hz vagy ms), növekvő sorrendben. */
  x: ReadonlyArray<number>;
  /** Függőleges értékek; `null` = érvénytelen pont (a vonal ott megszakad). */
  y: ReadonlyArray<number | null>;
  /** Burkolt fázis: a ±180°-os átugrásnál nincs függőleges vonal és nincs átlagolás. */
  wrap?: boolean;
  /** Átlátszóság (0–1) a vásznon. */
  alpha?: number;
  /** A szín a sorszám helyett (R20-kivételek): csatornaszín vagy a vízesés időskálája. */
  paint?: SeriesPaint;
  /** Alapból rejtett (a jelmagyarázat jelölőnégyzetével bekapcsolható; U3c: „Korrigált (számolt)” ellenőrzés mellett). */
  defaultHidden?: boolean;
  /**
   * B2b: sáv alakú görbe (pl. a pontok közti szórás): a `y` a sáv fél szélessége (±), a sáv `center ± y` között,
   * a görbe színével halványan kitöltve, vonal nélkül. A jelmagyarázat és a kurzor a szélességet mutatja („±12,3°”).
   */
  band?: { center: ReadonlyArray<number | null> };
}

export interface YAxisSpec {
  /** Tengelycím mértékegységgel, pl. „Fázis (°)”. */
  title: string;
  /** Mértékegység a kurzorértékhez („°”, „dB”, „ms”, „” = egység nélkül). */
  unit: string;
  range: [number, number];
  /** Rögzített rácsvonalak; ha nincs, 1-2-5 lépésköz. */
  ticks?: number[];
  /** Tizedesjegyek a kurzorértékben. */
  decimals: number;
  /** Előjel pozitív értéknél is (fázis, dB-eltérés). */
  signed?: boolean;
}

export interface XAxisSpec {
  kind: XAxisKind;
  title: string;
  /** Rögzített tartomány; ha nincs, az első görbe első és utolsó pontja. */
  domain?: [number, number];
}

export const FREQ_TICKS = [10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000] as const;

/** 1-2-5 sorozatú lépésköz, hogy kb. `target` rácsvonal legyen a tartományban. */
export function niceStep(span: number, target: number): number {
  const raw = Math.abs(span) / Math.max(1, target);
  const mag = Math.pow(10, Math.floor(Math.log10(Math.max(raw, 1e-9))));
  return [1, 2, 5, 10].map((m) => m * mag).find((s) => s >= raw - 1e-12) ?? raw;
}

/** Rácsvonalak 1-2-5 lépésközzel a [lo, hi] tartományban. */
export function niceTicks(lo: number, hi: number, target: number): { ticks: number[]; step: number } {
  const step = niceStep(hi - lo, target);
  const ticks: number[] = [];
  for (let v = Math.ceil(lo / step - 1e-9) * step; v <= hi + step * 1e-9; v += step) ticks.push(Math.abs(v) < step * 1e-9 ? 0 : v);
  return { ticks, step };
}

/**
 * A mellékvonalak lépésköze (B2, R20 1-2-5): 10 → 5, 2 → 1, 5 → 1 (a főlépés mantisszája szerint), így a
 * mellékvonal is az 1-2-5 sorba esik (pl. 10 dB-es felirat, 5 dB-es vonal).
 */
export function minorStep(step: number): number {
  const mag = Math.pow(10, Math.floor(Math.log10(Math.max(step, 1e-12)) + 1e-9));
  const m = Math.round(step / mag);
  return m === 5 ? step / 5 : step / 2;
}

/** Képpont egy feliratos rácsvonalra a függőleges tengelyen (B2): ebből jön a feliratok kívánt száma. */
export const Y_LABEL_PX = 30;

/**
 * Függőleges rács (B2, R20): feliratos fővonalak 1-2-5 lépésközzel, a rajzterület magasságához igazítva (kb.
 * `Y_LABEL_PX` képpontonként egy), és felirat nélküli mellékvonalak (`minorStep`). Rögzített `ticks` esetén azok a
 * fővonalak, mellékvonal nincs.
 */
export function yGrid(
  lo: number,
  hi: number,
  plotH: number,
  fixed?: ReadonlyArray<number>
): { ticks: number[]; step: number; minor: number[] } {
  if (fixed) return { ticks: [...fixed], step: 1, minor: [] };
  const target = Math.max(4, Math.floor(plotH / Y_LABEL_PX));
  const { ticks, step } = niceTicks(lo, hi, target);
  return { ticks, step, minor: minorBetween(lo, hi, step) };
}

/** A mellékvonalak a [lo, hi] tartományban, a fővonalak kivételével. */
export function minorBetween(lo: number, hi: number, step: number): number[] {
  const ms = minorStep(step);
  const out: number[] = [];
  for (let v = Math.ceil(lo / ms - 1e-9) * ms; v <= hi + ms * 1e-9; v += ms) {
    const r = v / step;
    if (Math.abs(r - Math.round(r)) < 1e-6) continue;
    out.push(Math.abs(v) < ms * 1e-9 ? 0 : v);
  }
  return out;
}

/**
 * Felirat nélküli mellékvonalak a frekvenciatengelyen (B2): dekádonként 1…9 × 10^k (pl. 30, 40, 60–90, 300 Hz),
 * a már feliratozott értékek kivételével.
 */
export function freqMinorTicks(lo: number, hi: number, labeled: ReadonlyArray<number>): number[] {
  if (!(lo > 0) || !(hi > lo)) return [];
  const out: number[] = [];
  for (let e = Math.floor(Math.log10(lo)); e <= Math.ceil(Math.log10(hi)); e++) {
    const mag = Math.pow(10, e);
    for (let m = 1; m <= 9; m++) {
      const f = m * mag;
      if (f < lo * 0.999 || f > hi * 1.001) continue;
      if (labeled.some((v) => Math.abs(v - f) <= f * 1e-6)) continue;
      out.push(f);
    }
  }
  return out;
}

/** A frekvenciarács a tartományban (10-20-50… Hz). */
export function freqTicks(lo: number, hi: number): number[] {
  return FREQ_TICKS.filter((f) => f >= lo * 0.999 && f <= hi * 1.001);
}

/** Az x-tartomány: rögzített, vagy az első nem üres görbéé. */
export function xDomain(axis: XAxisSpec, series: ReadonlyArray<ChartSeries>): [number, number] | null {
  if (axis.domain) return axis.domain;
  const first = series.find((s) => s.x.length > 1);
  if (!first) return null;
  const lo = first.x[0]!;
  const hi = first.x[first.x.length - 1]!;
  if (!(hi > lo) || (axis.kind === "logFreq" && !(lo > 0))) return null;
  return [lo, hi];
}

/** Az első index, amelyre `x[i] >= v` (bináris keresés növekvő tömbön). */
function lowerBound(x: ReadonlyArray<number>, v: number): number {
  let lo = 0;
  let hi = x.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (x[mid]! < v) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

/**
 * A görbe értéke a kurzornál: lineáris interpoláció a két szomszédos érvényes pont között (frekvencián a
 * logaritmikus tengely szerint). Ha az egyik szomszéd érvénytelen, a közelebbi érvényes; burkolt fázisnál a ±180°-os
 * átugráson át nincs interpoláció (a közelebbi pont). A tartományon kívül `null`.
 */
export function valueAt(s: ChartSeries, cx: number, axisKind: XAxisKind): number | null {
  const n = Math.min(s.x.length, s.y.length);
  if (n === 0 || !Number.isFinite(cx)) return null;
  if (cx < s.x[0]! || cx > s.x[n - 1]!) return null;
  const i = lowerBound(s.x, cx);
  if (i < n && s.x[i] === cx) {
    const v = s.y[i];
    return typeof v === "number" && Number.isFinite(v) ? v : null;
  }
  const a = i - 1;
  const b = i;
  const va = a >= 0 ? s.y[a] : null;
  const vb = b < n ? s.y[b] : null;
  const okA = typeof va === "number" && Number.isFinite(va);
  const okB = typeof vb === "number" && Number.isFinite(vb);
  if (!okA && !okB) return null;
  const pos = (x: number) => (axisKind === "logFreq" ? Math.log10(x) : x);
  const xa = pos(s.x[a]!);
  const xb = pos(s.x[b]!);
  const t = xb > xa ? (pos(cx) - xa) / (xb - xa) : 0;
  if (!okA) return vb as number;
  if (!okB) return va as number;
  if (s.wrap && Math.abs((vb as number) - (va as number)) > 180) return t < 0.5 ? (va as number) : (vb as number);
  return (va as number) + ((vb as number) - (va as number)) * t;
}

/** Kurzorlépés billentyűvel: frekvencián 1/48 oktáv (nagy lépés: 1/3 oktáv), időben a tartomány 1/200-a (1/20-a). */
export function stepCursor(
  cx: number,
  dir: -1 | 1,
  big: boolean,
  axisKind: XAxisKind,
  domain: [number, number]
): number {
  const [lo, hi] = domain;
  const next =
    axisKind === "logFreq" ? cx * Math.pow(2, (dir * (big ? 1 / 3 : 1 / 48))) : cx + (dir * (hi - lo)) / (big ? 20 : 200);
  return Math.max(lo, Math.min(hi, next));
}

/** A kurzor kezdőhelye: frekvencián 1 kHz (ha a tartományban van), különben a tartomány közepe. */
export function defaultCursor(axisKind: XAxisKind, domain: [number, number]): number {
  const [lo, hi] = domain;
  if (axisKind === "logFreq") return lo <= 1000 && hi >= 1000 ? 1000 : Math.sqrt(lo * hi);
  return (lo + hi) / 2;
}

function nf(lang: string, digits: number, signed = false): Intl.NumberFormat {
  return new Intl.NumberFormat(lang || "en", {
    minimumFractionDigits: digits,
    maximumFractionDigits: digits,
    signDisplay: signed ? "exceptZero" : "auto",
    useGrouping: false,
  });
}

/** Frekvencia a kurzorsorban: „105 Hz”, „20,0 Hz”, „1,00 kHz”, „12,5 kHz” (a nyelv tizedesjelével). */
export function formatFreq(hz: number, lang: string): string {
  if (hz >= 1000) {
    const k = hz / 1000;
    return `${nf(lang, k >= 10 ? 1 : 2).format(k)} kHz`;
  }
  return `${nf(lang, hz >= 100 ? 0 : 1).format(hz)} Hz`;
}

/** Idő a kurzorsorban: „12,3 ms” / „250 ms”. */
export function formatMs(ms: number, lang: string): string {
  return `${nf(lang, Math.abs(ms) >= 100 ? 0 : 1).format(ms)} ms`;
}

export function formatX(x: number, axisKind: XAxisKind, lang: string): string {
  return axisKind === "logFreq" ? formatFreq(x, lang) : formatMs(x, lang);
}

/** Érték egységgel: „−25,7°”, „+3,1 dB”, „0,42”. A fok jel szóköz nélkül áll. */
export function formatValue(v: number, axis: Pick<YAxisSpec, "unit" | "decimals" | "signed">, lang: string): string {
  const s = nf(lang, axis.decimals, axis.signed).format(v).replace("-", "−");
  if (!axis.unit) return s;
  return axis.unit === "°" ? `${s}°` : `${s} ${axis.unit}`;
}

/** Rácsfelirat a frekvenciatengelyen: „20”, „500”, „1k”, „20k”. */
export function freqTickLabel(f: number): string {
  return f >= 1000 ? `${f / 1000}k` : String(f);
}

/** Rácsfelirat a lépésköz szerinti tizedesjeggyel. */
export function tickLabel(v: number, step: number): string {
  const digits = step >= 1 ? 0 : Math.min(3, Math.ceil(-Math.log10(step) - 1e-9));
  return v.toFixed(digits);
}

/** Táblázat a látható görbékből: az első görbe rácsa a sorok, a többi görbe értéke ugyanott (`valueAt`). */
export function buildTable(
  series: ReadonlyArray<ChartSeries>,
  axisKind: XAxisKind
): { x: number[]; cols: Array<Array<number | null>> } {
  const base = series.find((s) => s.x.length > 0);
  if (!base) return { x: [], cols: [] };
  const x = base.x.slice(0, Math.min(base.x.length, base.y.length));
  const cols = series.map((s) =>
    s === base
      ? x.map((_, i) => {
          const v = s.y[i];
          return typeof v === "number" && Number.isFinite(v) ? v : null;
        })
      : x.map((xv) => valueAt(s, xv, axisKind))
  );
  return { x, cols };
}

/**
 * Szövegexport a látható görbékből: tabulátorral tagolt oszlopok, fejléc a tengelycímekkel és a görbék nevével;
 * az érvénytelen érték „nan” (ahogy a meglévő `Hz dB` szövegexportok is géppel olvashatók maradnak).
 * Ha `note` meg van adva (pl. megjelenítési simítás, J4b), első `# `-sorban megelőzi az oszlopfejlécet.
 */
export function buildExportText(
  series: ReadonlyArray<ChartSeries>,
  axisKind: XAxisKind,
  xTitle: string,
  yTitle: string,
  note?: string
): string {
  const { x, cols } = buildTable(series, axisKind);
  const head = [`# ${xTitle}`, ...series.map((s) => `${s.label} – ${yTitle}`)].join("\t");
  const lines = x.map((xv, i) =>
    [xv.toPrecision(6), ...cols.map((c) => (c[i] === null ? "nan" : (c[i] as number).toFixed(4)))].join("\t")
  );
  const prefix = note ? [`# ${note}`] : [];
  return [...prefix, head, ...lines].join("\n") + "\n";
}
