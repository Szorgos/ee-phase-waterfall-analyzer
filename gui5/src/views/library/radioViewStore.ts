import { create } from "zustand";

/**
 * A Rádió alnézet „Új állomás” gombja a nézet felső sorában áll (az elfogadott rajz szerint), az állomás ablaka
 * pedig a színpadon nyílik: a kettő külön részfa, ezért az ablak állapota itt van. A `RadioPane` a megjelenésekor
 * alaphelyzetbe állítja, így egy korábban nyitva hagyott ablak nem tér vissza.
 */
export interface StationModalState {
  mode: "add" | "edit";
  id?: string;
  name: string;
  url: string;
}

interface RadioViewState {
  stationModal: StationModalState | null;
  openAdd: () => void;
  openEdit: (station: { id: string; name: string; url: string }) => void;
  patchModal: (patch: Partial<Pick<StationModalState, "name" | "url">>) => void;
  closeModal: () => void;
}

export const useRadioViewStore = create<RadioViewState>((set) => ({
  stationModal: null,
  openAdd: () => set({ stationModal: { mode: "add", name: "", url: "https://" } }),
  openEdit: (station) => set({ stationModal: { mode: "edit", id: station.id, name: station.name, url: station.url } }),
  patchModal: (patch) => set((s) => (s.stationModal ? { stationModal: { ...s.stationModal, ...patch } } : s)),
  closeModal: () => set({ stationModal: null }),
}));
