import { useEffect, useLayoutEffect, useState, type RefObject } from "react";
import { PHOTO_FULL_CROP, type PhotoCrop } from "@/analog/photoVu";

export interface FitStageOptions {
  /** Legnagyobb megengedett nagyítás (pl. teljes képernyőn 1,2, hogy az 1600×900-as alap ne legyen életlen). */
  maxScale?: number;
  /** Függőleges ráhagyás oldalanként CSS-képpontban (pl. teljes képernyős vezérlősáv miatt). */
  padY?: number;
}

/**
 * A „Fotó – élő” rajzok közös színpada: az 1600×900-as fotóalaplap (és a rá vetített síkok) egy kivágását
 * arányosan, középre illeszti a rendelkezésre álló helyre. Csak méretváltáskor fut (ResizeObserver), képkockánként
 * nem; a kivágáson kívüli rész a gazdaelem `overflow: hidden`-je miatt nem látszik.
 */
export function useFitStage(
  hostRef: RefObject<HTMLDivElement | null>,
  stageRef: RefObject<HTMLDivElement | null>,
  crop: PhotoCrop = PHOTO_FULL_CROP,
  /**
   * Ha meg van adva: ez az `overflow: hidden` doboz (a színpad szülője) pontosan a kivágás helyére és méretére
   * kerül, és a színpad benne tolódik el, így a kivágáson kívüli rész akkor sem látszik, ha a gazdaelem
   * oldalaránya más (telefonos kivágásoknál a szomszéd mérő).
   */
  clipRef?: RefObject<HTMLDivElement | null>,
  options?: FitStageOptions
): void {
  const maxScale = options?.maxScale ?? Number.POSITIVE_INFINITY;
  const padY = options?.padY ?? 0;
  useEffect(() => {
    const host = hostRef.current;
    const stage = stageRef.current;
    if (!host || !stage) return;
    const clip = clipRef?.current ?? null;
    const fit = () => {
      const w = host.clientWidth;
      const h = host.clientHeight;
      if (!(w > 0 && h > 0)) return;
      const effH = padY > 0 ? Math.max(100, h - padY * 2) : h;
      const s = Math.min(w / crop.width, effH / crop.height, maxScale);
      const left = (w - crop.width * s) / 2;
      const top = (h - crop.height * s) / 2;
      let tx = left - crop.x * s;
      let ty = top - crop.y * s;
      if (clip) {
        clip.style.left = `${left.toFixed(1)}px`;
        clip.style.top = `${top.toFixed(1)}px`;
        clip.style.width = `${(crop.width * s).toFixed(1)}px`;
        clip.style.height = `${(crop.height * s).toFixed(1)}px`;
        tx = -crop.x * s;
        ty = -crop.y * s;
      }
      stage.style.transform = `translate(${tx.toFixed(1)}px, ${ty.toFixed(1)}px) scale(${s.toFixed(5)})`;
    };
    fit();
    if (typeof ResizeObserver === "undefined") return;
    const ro = new ResizeObserver(fit);
    ro.observe(host);
    return () => ro.disconnect();
  }, [hostRef, stageRef, crop, clipRef, maxScale, padY]);
}

/** Keskeny-e a gazdaelem (`px` CSS-képpontnál keskenyebb); csak akkor rajzol újra, ha az érték megváltozik. */
export function useNarrowHost(hostRef: RefObject<HTMLDivElement | null>, px: number): boolean {
  const [narrow, setNarrow] = useState(false);
  useLayoutEffect(() => {
    const host = hostRef.current;
    if (!host) return;
    const check = () => {
      const w = host.clientWidth;
      setNarrow(w > 0 && w < px);
    };
    check();
    if (typeof ResizeObserver === "undefined") return;
    const ro = new ResizeObserver(check);
    ro.observe(host);
    return () => ro.disconnect();
  }, [hostRef, px]);
  return narrow;
}
