// Grafikon-adatpaletta és vonalminták (DESIGN.md 12. pont, R20).
// A szín a mérési pontból jön (pontonként állandó), a vonalminta a görbe fajtájából: így szín nélkül is megkülönböztethetők.

/** Az `--series-N` tokenek száma (tokens.css). */
export const SERIES_COUNT = 6;

/** A görbe fajtája; a minta a fajtához kötött, nem a ponthoz. */
export type SeriesKind = "measured" | "minimum" | "excess" | "target" | "corrected";

/** Canvas `setLineDash` minták, 2 px-es vonalvastagságra méretezve. A `measured` mindig folytonos. */
export const SERIES_DASH: Readonly<Record<SeriesKind, readonly number[]>> = {
  measured: [],
  minimum: [7, 4],
  excess: [2, 3.5],
  target: [10, 3, 2, 3],
  corrected: [1, 3],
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
