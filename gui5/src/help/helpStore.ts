import { create } from "zustand";
import { useSystemStore, type ActiveModalId } from "@/store/systemStore";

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

/** Az az ablak, amelyből a Súgót megnyitották (pl. a mérés ablaka); bezáráskor ide térünk vissza. */
let returnTo: ActiveModalId = null;

/** A Súgó megnyitása; cikkel egy nézetből, cikk nélkül a „…” menüből. */
export function openHelp(articleId: string | null = null): void {
  const from = useSystemStore.getState().activeModal;
  returnTo = from === "help" ? returnTo : from;
  useHelpStore.setState({ articleId, query: "", mode: "read" });
  useSystemStore.getState().openModal("help");
}

/** Bezárás úgy, hogy a hívó nyit meg mást: a korábbi ablak nem jön vissza. */
export function leaveHelp(): void {
  returnTo = null;
  useSystemStore.getState().closeModal();
}

export function closeHelp(): void {
  const back = returnTo;
  returnTo = null;
  const sys = useSystemStore.getState();
  if (back) sys.openModal(back);
  else sys.closeModal();
}
