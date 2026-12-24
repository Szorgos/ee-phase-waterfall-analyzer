// Grafikon-adatpaletta és vonalminták (DESIGN.md 12. pont, R20).
// A szín a mérési pontból jön (pontonként állandó), a vonalminta a görbe fajtájából: így szín nélkül is megkülönböztethetők.

/** Az `--series-N` tokenek száma (tokens.css). */
export const SERIES_COUNT = 6;

/** A görbe fajtája; a minta a fajtához kötött, nem a ponthoz. */
export type SeriesKind = "measured" | "minimum" | "excess" | "target" | "corrected" | "error" | "verified" | "modelled" | "noise";

/**
 * Canvas `setLineDash` minták a `SERIES_WIDTH` vastagsághoz. A `measured` mindig folytonos. A pontozott fajták
 * kerek végűek (`SERIES_CAP`) és 0 hosszú szakaszokból állnak: így a pont a vonal vastagságával egyező kör, nem
 * halvány vonás.
 */
export const SERIES_DASH: Readonly<Record<SeriesKind, readonly number[]>> = {
  measured: [],
  minimum: [8, 4],
  excess: [0, 6],
  target: [10, 5, 0, 5],
  corrected: [0, 4],
  error: [14, 4, 3, 4],
  // U3c: ellenőrző mérés (mért, korrekcióval): hosszú szaggatás (a tulajdonos döntése, D2, 2026-12-20)
  verified: [16, 4],
  // Szobarajz: modellből számított, nem mért görbe: rövid, sűrű szaggatás
  modelled: [5, 3],
  // A mérés előtti csend zajgörbéje: egy hosszú és két rövid szakasz
  noise: [12, 3, 3, 3, 3, 3],
};

/**
 * Vonalvastagság (CSS px). A nem folytonos vonal vastagabb, mert sötét témán a 2 px alatti szaggatott és pontozott
 * vonal halvány (a tulajdonos megfigyelése a bemutatón, 2026-12-09).
 */
export const SERIES_WIDTH: Readonly<Record<SeriesKind, number>> = {
  measured: 2,
  minimum: 2.5,
  excess: 2.5,
  target: 2.5,
  corrected: 2.5,
  error: 2.5,
  verified: 2.5,
  modelled: 2.5,
  noise: 2.5,
};

/** Vonalvég: a pontot tartalmazó minták kerek végűek (a 0 hosszú szakaszból így lesz pont). */
export const SERIES_CAP: Readonly<Record<SeriesKind, "butt" | "round">> = {
  measured: "butt",
  minimum: "butt",
  excess: "round",
  target: "round",
  corrected: "round",
  error: "butt",
  verified: "butt",
  modelled: "butt",
  noise: "butt",
};

/** J5 – Fejhallgató-összevetés öt görbefajtája (mindegyik saját vonalmintával, R20). */
export type HpCompareSeriesKind = "hp-raw" | "hp-target" | "hp-eq" | "hp-equalized" | "hp-error";

export const HP_COMPARE_SERIES_KINDS: readonly HpCompareSeriesKind[] = [
  "hp-raw",
  "hp-target",
  "hp-eq",
  "hp-equalized",
  "hp-error",
];

export const HP_SERIES_DASH: Readonly<Record<HpCompareSeriesKind, readonly number[]>> = {
  "hp-raw": SERIES_DASH.measured,
  "hp-target": SERIES_DASH.target,
  "hp-eq": SERIES_DASH.minimum,
  "hp-equalized": SERIES_DASH.corrected,
  "hp-error": SERIES_DASH.error,
};

export const HP_SERIES_WIDTH: Readonly<Record<HpCompareSeriesKind, number>> = {
  "hp-raw": SERIES_WIDTH.measured,
  "hp-target": SERIES_WIDTH.target,
  "hp-eq": SERIES_WIDTH.minimum,
  "hp-equalized": SERIES_WIDTH.corrected,
  "hp-error": SERIES_WIDTH.error,
};

export const HP_SERIES_CAP: Readonly<Record<HpCompareSeriesKind, "butt" | "round">> = {
  "hp-raw": SERIES_CAP.measured,
  "hp-target": SERIES_CAP.target,
  "hp-eq": SERIES_CAP.minimum,
  "hp-equalized": SERIES_CAP.corrected,
  "hp-error": SERIES_CAP.error,
};

/** A pont sorszámához (0-tól) tartozó token neve; a 6. után körbeér. */
export function seriesToken(pointIndex: number): string {
  const n = ((Math.max(0, Math.floor(pointIndex)) % SERIES_COUNT) + 1);
  return `--series-${n}`;
}

/**
 * R20-kivétel (a tulajdonos döntése, 2026-12-18): piros adatszín a jobb csatornának és a vízesés időskálájának.
 * Nem a `--danger`: eltérő árnyalat, és a grafikonon hibajelzés nincs (DESIGN.md 12. pont).
 */
export const SERIES_RED = "--series-red";
/** A csatornás nézetek (Frekvenciamenet, Korrekció) színei: bal kék, jobb piros, cél sárga (világoson okker). */
export const CHANNEL_TOKENS = { left: "--series-1", right: SERIES_RED, target: "--series-6" } as const;
/** A vízesés időbeli színskálája, a korai szelettől a késeiig: sárga → piros → kék. */
export const CSD_TIME_RAMP: readonly string[] = ["--series-6", SERIES_RED, "--series-1"];
/** Minden adatszín-token, amelyet a rajzoló a témából kiolvas. */
export const SERIES_TOKENS: readonly string[] = [
  ...Array.from({ length: SERIES_COUNT }, (_, i) => `--series-${i + 1}`),
  SERIES_RED,
];

/**
 * A görbe színe, ha nem a pont sorszámából jön: egy token, vagy egy tokenskála pontja (`t` 0–1, a tokenek között
 * sRGB-ben keverve; a vászon és a jelmagyarázat ugyanígy keveri).
 */
export type SeriesPaint = { token: string } | { ramp: readonly string[]; t: number };

function rampSegment(ramp: readonly string[], t: number): [string, string, number] {
  const segs = Math.max(1, ramp.length - 1);
  const pos = Math.max(0, Math.min(1, Number.isFinite(t) ? t : 0)) * segs;
  const i = Math.min(Math.floor(pos), segs - 1);
  return [ramp[i]!, ramp[Math.min(i + 1, ramp.length - 1)]!, pos - i];
}

/** CSS-érték az SVG-mintához: `var(--token)` vagy `color-mix(in srgb, …)`. */
export function paintCss(colorIndex: number, paint?: SeriesPaint): string {
  if (!paint) return `var(${seriesToken(colorIndex)})`;
  if ("token" in paint) return `var(${paint.token})`;
  const [a, b, f] = rampSegment(paint.ramp, paint.t);
  if (f <= 0 || a === b) return `var(${a})`;
  if (f >= 1) return `var(${b})`;
  return `color-mix(in srgb, var(${a}) ${((1 - f) * 100).toFixed(1)}%, var(${b}))`;
}

function parseHex(s: string): [number, number, number] | null {
  const m = /^#([0-9a-f]{6})$/i.exec(s.trim());
  if (!m) return null;
  const n = parseInt(m[1]!, 16);
  return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
}

/** Két hex-szín sRGB-keveréke (`f` = a második aránya); nem hex értéknél a közelebbi. */
export function mixHex(a: string, b: string, f: number): string {
  const pa = parseHex(a);
  const pb = parseHex(b);
  if (!pa || !pb) return f < 0.5 ? a : b;
  const c = pa.map((v, i) => Math.round(v + (pb[i]! - v) * f));
  return `#${c.map((v) => v.toString(16).padStart(2, "0")).join("")}`;
}

/** A görbe színe a téma kiolvasott tokenjeiből (vászon). */
export function resolvePaint(tokens: Readonly<Record<string, string>>, colorIndex: number, paint: SeriesPaint | undefined, fallback: string): string {
  if (!paint) return tokens[seriesToken(colorIndex)] || fallback;
  if ("token" in paint) return tokens[paint.token] || fallback;
  const [a, b, f] = rampSegment(paint.ramp, paint.t);
  const ca = tokens[a] || fallback;
  const cb = tokens[b] || fallback;
  return f <= 0 ? ca : f >= 1 ? cb : mixHex(ca, cb, f);
}

/** Az aktuális téma színe a pont sorszámához; üres érték esetén a megadott tartalék. */
export function seriesColor(pointIndex: number, fallback = "#888888", root: Element = document.documentElement): string {
  return getComputedStyle(root).getPropertyValue(seriesToken(pointIndex)).trim() || fallback;
}
