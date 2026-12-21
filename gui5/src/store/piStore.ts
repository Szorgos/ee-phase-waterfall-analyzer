import { create } from "zustand";
import {
  applyPreset,
  loadPiLayout,
  savePiLayout,
  setElement,
  type PiElement,
  type PiLayout,
  type PiMachine,
  type PiPreset,
} from "@/utils/piLayout";

/** A Pi-nézet elrendezése: közös a Pi-nézet fogaskerekes paneljének és az asztali Beállításoknak. */
interface PiState {
  layout: PiLayout;
  setPreset: (preset: PiPreset) => void;
  setElement: (el: PiElement, on: boolean) => void;
  setMachine: (m: PiMachine) => void;
  /** tesztekhez és a tár újraolvasásához */
  reload: () => void;
}

export const usePiStore = create<PiState>((set, get) => {
  const commit = (layout: PiLayout) => {
    savePiLayout(layout);
    set({ layout });
  };
  return {
    layout: loadPiLayout(),
    setPreset: (preset) => commit(applyPreset(get().layout, preset)),
    setElement: (el, on) => commit(setElement(get().layout, el, on)),
    setMachine: (m) => commit({ ...get().layout, machine: m }),
    reload: () => set({ layout: loadPiLayout() }),
  };
});
