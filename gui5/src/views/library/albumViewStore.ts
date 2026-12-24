import { create } from "zustand";

/**
 * Az Albumok alnézet keresője és a rács / lista váltója a nézet felső sorában áll (az elfogadott terv szerint), az
 * albumok pedig a színpadon: a kettő külön részfa, ezért a közös állapotuk itt van.
 * A keresett szöveg csak a megnyitott alnézet idejére él (az `AlbumsPane` a megjelenésekor alaphelyzetbe állítja),
 * a megjelenítés módja a böngésző tárolójában marad meg.
 */
export type AlbumListMode = "grid" | "list";

const ALBUM_MODE_KEY = "aqulify_lib_album_view";

export function readAlbumMode(): AlbumListMode {
  try {
    return localStorage.getItem(ALBUM_MODE_KEY) === "list" ? "list" : "grid";
  } catch {
    return "grid";
  }
}

interface AlbumViewState {
  query: string;
  mode: AlbumListMode;
  setQuery: (query: string) => void;
  pickMode: (mode: AlbumListMode) => void;
  reset: () => void;
}

export const useAlbumViewStore = create<AlbumViewState>((set) => ({
  query: "",
  mode: readAlbumMode(),
  setQuery: (query) => set({ query }),
  pickMode: (mode) => {
    set({ mode });
    try {
      localStorage.setItem(ALBUM_MODE_KEY, mode);
    } catch {
      // a választás e nélkül is érvényes erre az alkalomra
    }
  },
  reset: () => set({ query: "", mode: readAlbumMode() }),
}));
