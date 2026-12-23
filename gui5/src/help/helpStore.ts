import { create } from "zustand";
import { useSystemStore } from "@/store/systemStore";

export interface HelpUiState {
  /** A nyitott cikk; null: a tartalomjegyzék kezdőlapja */
  articleId: string | null;
  query: string;
  /** `ai`: a „Másolás az AI-mnak” előnézete látszik a cikk helyén */
  mode: "read" | "ai";
  setQuery: (query: string) => void;
  showArticle: (id: string | null) => void;
  setMode: (mode: HelpUiState["mode"]) => void;
}

export const useHelpStore = create<HelpUiState>((set) => ({
  articleId: null,
  query: "",
  mode: "read",
  setQuery: (query) => set({ query }),
  showArticle: (id) => set({ articleId: id, mode: "read" }),
  setMode: (mode) => set({ mode }),
}));

/** A Súgó megnyitása; cikkel egy nézetből, cikk nélkül a „…” menüből. */
export function openHelp(articleId: string | null = null): void {
  useHelpStore.setState({ articleId, query: "", mode: "read" });
  useSystemStore.getState().openModal("help");
}
