import type { FreqRangeId } from "@/dsp/freqAxis";
import { shownEqRange, useDspStore } from "@/store/dspStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";

/** Az EQ-grafikon tényleges tengelye; a mérés megjelenésére vagy eltűnésére is frissül. */
export function useEqChartRange(): FreqRangeId {
  useTargetOverlayStore((s) => `${s.ownHpCurve !== null}|${s.slots.join()}|${s.activeSlot}`);
  useTargetLibrary((s) => s.items);
  return useDspStore(shownEqRange);
}
