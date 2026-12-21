/**
 * Kis kijelző (Pi) nézet vagy asztali nézet (terv-pi-kis-kijelzo-2026-12-21, 4.2 pont, B változat).
 *
 * Sorrend:
 * 1. a felhasználó kézi választása (`aqulify_display_mode` = `pi` | `desktop`),
 * 2. az URL kérése (`?mode=pi` vagy `?mode=desktop`, pl. a Pi-ablak indítója adja át),
 * 3. automatikus: a **fizikai képernyő** kicsi (fekvő és álló helyzetben is legfeljebb kb. 900×540).
 *
 * A döntés szándékosan nem az ablak méretéből (`innerWidth`) jön: egy keskenyre húzott asztali ablak nagy képernyőn
 * nem vált át magától. A kézi választás felülírja az URL-t, így az „Asztali” gomb választása újraindítás után is
 * megmarad; az „Automatikus” visszaadja a döntést az URL-nek és a képernyőnek.
 */

export type DisplayModePref = "auto" | "pi" | "desktop";
export type DisplayMode = "pi" | "desktop";

export const STORAGE_DISPLAY_MODE = "aqulify_display_mode";
/** A kis kijelző határa: a hosszabb oldal legfeljebb ennyi CSS-képpont… */
export const PI_SCREEN_MAX_LONG = 900;
/** …és a rövidebb oldal legfeljebb ennyi (800×480, 854×480, 1024×600 125 %-os nagyítással: 819×480). */
export const PI_SCREEN_MAX_SHORT = 540;

export function isDisplayModePref(v: unknown): v is DisplayModePref {
  return v === "auto" || v === "pi" || v === "desktop";
}

export function readDisplayModePref(): DisplayModePref {
  try {
    const raw = localStorage.getItem(STORAGE_DISPLAY_MODE);
    if (isDisplayModePref(raw)) return raw;
  } catch {
    // tár nélkül automatikus
  }
  return "auto";
}

export function saveDisplayModePref(pref: DisplayModePref): void {
  try {
    if (pref === "auto") localStorage.removeItem(STORAGE_DISPLAY_MODE);
    else localStorage.setItem(STORAGE_DISPLAY_MODE, pref);
  } catch {
    // tár nélkül csak a munkamenet idejére
  }
}

/** Az URL `mode` paramétere (`pi` | `desktop`), vagy null. */
export function readUrlDisplayMode(search: string = typeof window !== "undefined" ? window.location.search : ""): DisplayMode | null {
  try {
    const v = new URLSearchParams(search).get("mode");
    return v === "pi" || v === "desktop" ? v : null;
  } catch {
    return null;
  }
}

/** Kicsi-e a fizikai képernyő (a tájolástól függetlenül). Ismeretlen méretnél (0) nem. */
export function isSmallScreen(screenW: number, screenH: number): boolean {
  if (!(screenW > 0) || !(screenH > 0)) return false;
  const long = Math.max(screenW, screenH);
  const short = Math.min(screenW, screenH);
  return long <= PI_SCREEN_MAX_LONG && short <= PI_SCREEN_MAX_SHORT;
}

export function physicalScreenSize(): { w: number; h: number } {
  if (typeof window === "undefined" || !window.screen) return { w: 0, h: 0 };
  return { w: Number(window.screen.width) || 0, h: Number(window.screen.height) || 0 };
}

export interface DisplayModeInput {
  pref: DisplayModePref;
  urlMode: DisplayMode | null;
  screenW: number;
  screenH: number;
}

export function resolveDisplayMode({ pref, urlMode, screenW, screenH }: DisplayModeInput): DisplayMode {
  if (pref === "pi" || pref === "desktop") return pref;
  if (urlMode) return urlMode;
  return isSmallScreen(screenW, screenH) ? "pi" : "desktop";
}

/** Az induló döntés a valódi környezetből (tár, URL, képernyő). */
export function resolveInitialDisplayMode(pref: DisplayModePref = readDisplayModePref()): DisplayMode {
  const { w, h } = physicalScreenSize();
  return resolveDisplayMode({ pref, urlMode: readUrlDisplayMode(), screenW: w, screenH: h });
}

/** `?cursor=none`: érintőképernyős kioszknál a kurzor elrejtése (egérrel használt ablakban marad). */
export function readUrlHideCursor(search: string = typeof window !== "undefined" ? window.location.search : ""): boolean {
  try {
    return new URLSearchParams(search).get("cursor") === "none";
  } catch {
    return false;
  }
}
