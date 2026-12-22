/**
 * S5-2: a „Csatornák és dither” modul (kimeneti fokozat) alapállása. A megfordító gomb csak akkor kapcsolhatja be a
 * modult, ha a jobb csatorna megfordításán kívül minden értéke alapállásban van: így a bekapcsolás mást nem változtat.
 */

/** Az összes ismert mező alapállása, a jobb csatorna megfordítása nélkül. */
const NEUTRAL_REST: Readonly<Record<string, number>> = {
  delayL: 0,
  delayR: 0,
  gainL: 0,
  gainR: 0,
  invertL: 0,
  dither: 0,
  bits: 24,
};

/**
 * true: minden más érték semleges; false: valamelyik eltér; null: nem ismert (hiányzó, hibás vagy a felület által nem
 * ismert mező: ez utóbbiról nem tudható, hogy hallható-e).
 */
export function outstageRestNeutral(raw: Readonly<Record<string, unknown>> | object | null | undefined): boolean | null {
  if (!raw) return null;
  const src = raw as Readonly<Record<string, unknown>>;
  if (Object.keys(src).some((k) => k !== "invertR" && !(k in NEUTRAL_REST))) return null;
  let neutral = true;
  for (const [key, want] of Object.entries(NEUTRAL_REST)) {
    const v = src[key];
    const n = typeof v === "boolean" ? Number(v) : v;
    if (typeof n !== "number" || !Number.isFinite(n)) return null;
    if (n !== want) neutral = false;
  }
  return neutral;
}

/** `pending`: a gomb elküldte a bekapcsolást; `on`: a motor visszaigazolta, a visszavonás kikapcsolhatja. */
export type OutstageAutoOn = "pending" | "on" | null;

export const OUTSTAGE_AUTO_ON_KEY = "aq5.lrpolModuleOn";

export function readOutstageAutoOn(): OutstageAutoOn {
  try {
    return localStorage.getItem(OUTSTAGE_AUTO_ON_KEY) === "1" ? "on" : null;
  } catch {
    return null;
  }
}

export function writeOutstageAutoOn(v: OutstageAutoOn): void {
  try {
    if (v === "on") localStorage.setItem(OUTSTAGE_AUTO_ON_KEY, "1");
    else localStorage.removeItem(OUTSTAGE_AUTO_ON_KEY);
  } catch {
    // tároló nélkül a jelzés csak a munkamenetig él
  }
}

/** A jelzés a motor új állapota után: csak addig él, amíg a gomb által beállított állás szól, és más nem változott. */
export function nextOutstageAutoOn(
  cur: OutstageAutoOn,
  engine: { on: boolean; invertR: boolean; restNeutral: boolean | null }
): OutstageAutoOn {
  if (cur === null) return null;
  if (engine.on && engine.invertR && engine.restNeutral === true) return "on";
  return cur === "pending" ? "pending" : null;
}
