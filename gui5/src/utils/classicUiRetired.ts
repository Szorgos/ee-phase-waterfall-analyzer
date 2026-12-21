/**
 * A 4.x (régi) felület megszűnt (a tulajdonos döntése, 2026-12-21). Aki eddig azt választotta, annál a
 * `aqulify_ui_version` kulcs értéke "4". Az első 5.0-s induláskor ezt egyszer kiolvassuk és töröljük: ha "4" volt,
 * egyszeri tájékoztató sáv jelenik meg. A kulcsot más nem olvassa, ezért minden értékénél törölhető.
 */
const KEY = "aqulify_ui_version";

let cached: boolean | null = null;

/** Igaz, ha a felhasználó eddig a régi felületet választotta. Első híváskor törli a kulcsot; az eredmény a munkamenetben megmarad. */
export function takeClassicUiRetiredNotice(): boolean {
  if (cached !== null) return cached;
  cached = false;
  try {
    cached = localStorage.getItem(KEY) === "4";
    localStorage.removeItem(KEY);
  } catch {
    // Tároló nélkül nincs mit jelezni
  }
  return cached;
}

/** Csak tesztekhez: a gyorsítótár ürítése. */
export function resetClassicUiRetiredNoticeForTest(): void {
  cached = null;
}
