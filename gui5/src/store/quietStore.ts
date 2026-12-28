/**
 * „Audiofil úri huncutság” (belső nevén `quietPlayback`): mikor szünetelnek a grafikonok.
 *
 * A motor mondja meg, hogy a mód most hat-e (`status.quiet.active`); a felület erre lemondja a spektrumot
 * (`ws/session.ts`), és nem rajzol. A „Mutasd most” addig tartja vissza a grafikonokat, amíg a mód hatása véget nem ér.
 */
import { create } from "zustand";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";

interface QuietUiState {
  /** „Mutasd most”: a grafikonok a mód mellett is mennek */
  showNow: boolean;
  /** Nyitott teljes képernyős grafikonok száma: ezeket a felhasználó külön kérte, nem tűnnek el alóla */
  holds: number;
  show: () => void;
  /** Teljes képernyő nyitása; a visszaadott függvény a zárása */
  hold: () => () => void;
}

export const useQuietStore = create<QuietUiState>((set) => ({
  showNow: false,
  holds: 0,
  show: () => set({ showNow: true }),
  hold: () => {
    set((s) => ({ holds: s.holds + 1 }));
    let held = true;
    return () => {
      if (held) set((s) => ({ holds: s.holds - 1 }));
      held = false;
    };
  },
}));

const isActive = (s: ReturnType<typeof useSystemStore.getState>) => s.lastStatus?.quiet?.active === true;
const isWatched = (s: QuietUiState) => s.showNow || s.holds > 0;

/** Szünetelnek-e most a grafikonok. */
export function quietPausedNow(): boolean {
  return (
    isActive(useSystemStore.getState()) &&
    useAppStore.getState().connectionPhase === "connected" &&
    !isWatched(useQuietStore.getState())
  );
}

export function useQuietPaused(): boolean {
  const active = useSystemStore(isActive);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const watched = useQuietStore(isWatched);
  return active && connected && !watched;
}

/** Szól, ha a szünetelés változhatott; a hatás végén a „Mutasd most” is lejár. */
export function watchQuiet(onChange: () => void): () => void {
  let active = isActive(useSystemStore.getState());
  const unsubSys = useSystemStore.subscribe((s) => {
    const next = isActive(s);
    if (next === active) return;
    active = next;
    if (!next) useQuietStore.setState({ showNow: false });
    onChange();
  });
  const unsubUi = useQuietStore.subscribe(onChange);
  return () => {
    unsubSys();
    unsubUi();
  };
}