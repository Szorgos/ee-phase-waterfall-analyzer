/** A grafikon alatti „EQ készítése ehhez a célhoz” gomb kérése az import ablaknak: melyik méréssel és céllal nyíljon. */
import { create } from "zustand";
import type { FrCurve } from "@/dsp/headphoneTarget";
import type { IndexItemLike } from "@/dsp/rigMap";

export interface FitSeed {
  /** A cél azonosítója a „Cél” menüben. */
  id: string;
  label: string;
  /** A cél görbéje, ahogy a grafikon ismeri; saját tárbeli célnál null (a panel a tárból veszi). */
  curve: FrCurve | null;
}

interface EqFitRequestState {
  request: { item: IndexItemLike; seed: FitSeed } | null;
  ask: (item: IndexItemLike, seed: FitSeed) => void;
  clear: () => void;
}

export const useEqFitRequest = create<EqFitRequestState>((set) => ({
  request: null,
  ask: (item, seed) => set({ request: { item, seed } }),
  clear: () => set({ request: null }),
}));
