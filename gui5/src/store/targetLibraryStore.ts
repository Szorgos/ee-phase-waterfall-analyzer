/**
 * A saját célgörbe-tár állapota (a szerkesztő és az igazító célgörbe-választója közös). Minden módosítás előbb a
 * helyi tárba íródik; az állapot csak sikeres mentés után változik, így a felület mindig a valóban mentett tartalmat
 * mutatja.
 */
import { create } from "zustand";
import {
  loadTargetLibrary,
  saveTargetLibrary,
  TARGET_LIBRARY_KEY,
  type LibraryProblem,
  type LibrarySaveResult,
  type TargetCurveDoc,
} from "@/dsp/targetLibrary";

interface TargetLibraryState {
  loaded: boolean;
  items: TargetCurveDoc[];
  unreadable: unknown[];
  readOnly: boolean;
  problem: LibraryProblem | null;
  /** A legutóbbi sikeres mentés (vagy betöltés) mérete karakterben. */
  chars: number;
  reload: () => void;
  /** Új elem felvétele vagy meglévő (azonos `id`) cseréje. */
  upsert: (doc: TargetCurveDoc) => LibrarySaveResult;
  remove: (id: string) => LibrarySaveResult;
}

export const useTargetLibrary = create<TargetLibraryState>((set, get) => {
  const commit = (items: TargetCurveDoc[]): LibrarySaveResult => {
    const s = get();
    if (s.readOnly) return { ok: false, error: "read_only", chars: s.chars };
    const res = saveTargetLibrary(items, s.unreadable);
    if (res.ok) set({ items, chars: res.chars });
    return res;
  };
  return {
    loaded: false,
    items: [],
    unreadable: [],
    readOnly: false,
    problem: null,
    chars: 0,
    reload: () => {
      const r = loadTargetLibrary();
      let chars = 0;
      try {
        chars = localStorage.getItem(TARGET_LIBRARY_KEY)?.length ?? 0;
      } catch {
        chars = 0;
      }
      set({ loaded: true, items: r.items, unreadable: r.unreadable, readOnly: r.readOnly, problem: r.problem, chars });
    },
    upsert: (doc) => {
      const items = get().items;
      const i = items.findIndex((d) => d.id === doc.id);
      return commit(i < 0 ? [...items, doc] : items.map((d, k) => (k === i ? doc : d)));
    },
    remove: (id) => commit(get().items.filter((d) => d.id !== id)),
  };
});
