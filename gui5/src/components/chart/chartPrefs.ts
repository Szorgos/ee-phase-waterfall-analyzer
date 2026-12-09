import { create } from "zustand";

/**
 * A grafikonok megjelenítési beállításai: rejtett görbék és táblázatos nézet, grafikononként (`chartId`).
 * Modulszintű tár, ezért a beállítás nézetváltás (a grafikon újracsatolása) után is megmarad. Nem kerül a
 * motorhoz és a `localStorage`-ba; a tartós mentés az F3 nézetével jön.
 */
interface ChartPrefsState {
  hidden: Record<string, true>;
  table: Record<string, boolean>;
  toggleHidden: (chartId: string, seriesId: string) => void;
  setTable: (chartId: string, on: boolean) => void;
}

export const hiddenKey = (chartId: string, seriesId: string) => `${chartId}:${seriesId}`;

export const useChartPrefs = create<ChartPrefsState>((set) => ({
  hidden: {},
  table: {},
  toggleHidden: (chartId, seriesId) =>
    set((prev) => {
      const k = hiddenKey(chartId, seriesId);
      const next = { ...prev.hidden };
      if (next[k]) delete next[k];
      else next[k] = true;
      return { hidden: next };
    }),
  setTable: (chartId, on) => set((prev) => ({ table: { ...prev.table, [chartId]: on } })),
}));
