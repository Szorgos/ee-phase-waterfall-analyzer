import { create } from "zustand";

/**
 * A felső sáv (V3 1d) alkalmazkodási fokozatai:
 * 0: teljes (normál fül-padding, minden jobb oldali elem kint)
 * 1: tömörebb fül-padding és sávköz, minden fül szöveges, minden jobb oldali elem kint
 * 2: tömör jobb oldal (nyelv, wifi-ikon, mintavétel-utótag, fiókgomb felirat elrejtve;
 *    elérhetők maradnak a „…” menüből és/vagy aria/title/sr-only úton), mind az 5 fül szöveges
 * 3: ikon-fülek (a felirat aria-label és title marad), márkanév „Aq” ikonra szűkül
 * 4: szélsőségesen keskeny ablak – a gépválasztó és a „+” gomb is a „…” menübe kerül
 * 5: telefon – a 4. fokozat sem fér el egy sorban, ezért a fülsor saját, második sorba törik
 *    (a 4. fokozat tömörítései megmaradnak; egysoros szélességet erre nem mérünk)
 */
export type TopbarTier = 0 | 1 | 2 | 3 | 4 | 5;

export type TopbarTierWidths = readonly [number, number, number, number, number];

/** Minimális tartalék (px) ahhoz, hogy egy fokozat biztonsággal elférjen. */
export const TOPBAR_FIT_MARGIN_PX = 4;

/** Hiszterézis (px) a bővüléskori visszalépéshez, hogy 1 px-es átméretezésnél ne ugráljon. */
export const TOPBAR_HYSTERESIS_PX = 8;

/**
 * Biztosítja, hogy a fokozatonként mért (nem összenyomott, max-content) szélességek
 * monoton nem-növekvők legyenek (req[0] >= req[1] >= req[2] >= req[3] >= req[4]).
 */
export function normalizeTierWidths(raw: TopbarTierWidths): TopbarTierWidths {
  const out: [number, number, number, number, number] = [raw[0], raw[1], raw[2], raw[3], raw[4]];
  for (let i = 1; i < 5; i++) {
    if (out[i]! > out[i - 1]!) {
      out[i] = out[i - 1]!;
    }
  }
  return out;
}

/**
 * A fokozatonként mért (max-content) szélességekből és hiszterézissel választja ki a megfelelő fokozatot.
 * - Szűküléskor (t >= currentTier): akkor marad/lép, ha `availableWidth >= req[t] + marginPx`.
 * - Bővüléskor (t < currentTier): csak akkor lép vissza bővebb fokozatra, ha
 *   `availableWidth >= req[t] + marginPx + hysteresisPx`.
 */
export function pickTopbarTier(
  availableWidth: number,
  rawWidths: TopbarTierWidths,
  currentTier: TopbarTier,
  marginPx = TOPBAR_FIT_MARGIN_PX,
  hysteresisPx = TOPBAR_HYSTERESIS_PX
): TopbarTier {
  if (!Number.isFinite(availableWidth) || availableWidth <= 0) return currentTier;
  const req = normalizeTierWidths(rawWidths);
  for (let t = 0 as 0 | 1 | 2 | 3 | 4; t <= 4; t = (t + 1) as 0 | 1 | 2 | 3 | 4) {
    const need = t < currentTier ? req[t] + marginPx + hysteresisPx : req[t] + marginPx;
    if (availableWidth >= need) return t;
  }
  // Egy sorban a legtömörebb (4.) fokozat sem fér el: kétsoros sáv, hogy semmi ne lógjon ki
  return 5;
}

interface TopbarState {
  tier: TopbarTier;
  setTier: (tier: TopbarTier) => void;
}

export const useTopbarStore = create<TopbarState>((set) => ({
  tier: 0,
  setTier: (tier) => set((prev) => (prev.tier === tier ? prev : { tier })),
}));
