// Grafikon-adatpaletta és vonalminták (DESIGN.md 12. pont, R20).
// A szín a mérési pontból jön (pontonként állandó), a vonalminta a görbe fajtájából: így szín nélkül is megkülönböztethetők.

/** Az `--series-N` tokenek száma (tokens.css). */
export const SERIES_COUNT = 6;

/** A görbe fajtája; a minta a fajtához kötött, nem a ponthoz. */
export type SeriesKind = "measured" | "minimum" | "excess" | "target" | "corrected" | "error";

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
};

/** Vonalvég: a pontot tartalmazó minták kerek végűek (a 0 hosszú szakaszból így lesz pont). */
export const SERIES_CAP: Readonly<Record<SeriesKind, "butt" | "round">> = {
  measured: "butt",
  minimum: "butt",
  excess: "round",
  target: "round",
  corrected: "round",
  error: "butt",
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

/** Az aktuális téma színe a pont sorszámához; üres érték esetén a megadott tartalék. */
export function seriesColor(pointIndex: number, fallback = "#888888", root: Element = document.documentElement): string {
  return getComputedStyle(root).getPropertyValue(seriesToken(pointIndex)).trim() || fallback;
}
