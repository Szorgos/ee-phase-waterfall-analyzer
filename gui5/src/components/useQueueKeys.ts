import { useEffect } from "react";
import { keyActionOf } from "@/store/keysStore";
import { usePlayerStore } from "@/store/playerStore";

/** A billentyűzet médiagombjai. Csak akkor jönnek ide, ha az ablak aktív: más programtól nem vesszük el őket. */
const MEDIA_KEYS: Record<string, "next" | "previous" | "toggle"> = {
  MediaTrackNext: "next",
  MediaTrackPrevious: "previous",
  MediaPlayPause: "toggle",
  MediaPlay: "toggle",
};

/** Léptetés a sorban az átírható billentyűkkel (keysStore) és a médiagombokkal, bármelyik nézetben; teljes képernyőn is. */
export function useQueueKeys(): void {
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (e.defaultPrevented) return;
      const media = MEDIA_KEYS[e.key];
      const own = media ? null : keyActionOf(e);
      const what = media ?? (own === "queueNext" ? "next" : own === "queuePrev" ? "previous" : null);
      if (!what) return;
      // Nyitott párbeszéd mögött a betűk nem léptetnek; a teljes képernyős kép nem párbeszéd
      if (!media && document.querySelector(':is([role="dialog"], [role="alertdialog"]):not([data-closed]):not(.aq-analog-fs)')) return;
      e.preventDefault();
      if (e.repeat) return;
      const p = usePlayerStore.getState();
      if (what === "toggle") p.togglePlay();
      else if (p.media.can[what]) p.mediaAction(what);
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, []);
}
