/**
 * Hangfal / Fejhallgató gyorsváltó (G3d): melyik két profil között vált az eszköztár két gombja.
 * Gépenkénti beállítás: a felület saját tárolójában van (`localStorage` `aqulify_quick_profiles`), a profilokkal nem
 * utazik, és a motornak nem megy belőle üzenet.
 */
import { create } from "zustand";

export const QUICK_PROFILES_STORAGE_KEY = "aqulify_quick_profiles";

export type QuickRole = "speaker" | "headphone";

interface Persisted {
  speaker: string | null;
  headphone: string | null;
}

function read(): Persisted {
  const empty: Persisted = { speaker: null, headphone: null };
  try {
    const raw = localStorage.getItem(QUICK_PROFILES_STORAGE_KEY);
    if (!raw) return empty;
    const o = JSON.parse(raw) as Partial<Persisted> | null;
    const name = (v: unknown) => (typeof v === "string" && v.length > 0 && v.length <= 200 ? v : null);
    return o && typeof o === "object" ? { speaker: name(o.speaker), headphone: name(o.headphone) } : empty;
  } catch {
    return empty;
  }
}

function write(p: Persisted): void {
  try {
    localStorage.setItem(QUICK_PROFILES_STORAGE_KEY, JSON.stringify(p));
  } catch {
    // Tár nélkül a beállítás a munkamenet végéig él
  }
}

export interface QuickProfilesState extends Persisted {
  /** A szerephez rendelt profil; null: a hozzárendelés törlése. */
  setQuickProfile: (role: QuickRole, name: string | null) => void;
  /** Átnevezett profil követése: a régi névre mutató hozzárendelés az új névre vált. */
  renameQuickProfile: (oldName: string, newName: string) => void;
  hydrateFromStorage: () => void;
}

export const useQuickProfiles = create<QuickProfilesState>((set, get) => ({
  ...read(),
  setQuickProfile: (role, name) => {
    set({ [role]: name && name.length > 0 ? name : null } as Pick<Persisted, QuickRole>);
    write({ speaker: get().speaker, headphone: get().headphone });
  },
  renameQuickProfile: (oldName, newName) => {
    const s = get();
    if (s.speaker !== oldName && s.headphone !== oldName) return;
    set({
      speaker: s.speaker === oldName ? newName : s.speaker,
      headphone: s.headphone === oldName ? newName : s.headphone,
    });
    write({ speaker: get().speaker, headphone: get().headphone });
  },
  hydrateFromStorage: () => set(read()),
}));
