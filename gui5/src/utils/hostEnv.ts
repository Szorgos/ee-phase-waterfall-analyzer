/**
 * A rajzoló környezet jelzései a V3 kerethez (DESIGN.md 2.0, 3.1 pont és R22).
 *
 * - `isWebKitGtk()`: a „Mérés: WebKitGTK vs Chromium” munkamenet UA-szabálya (terv 2.1). Csak arra szolgál, hogy
 *   WebKitGTK-n ne fusson a lépcsős belépő és a kör alakú témaváltás. Natív változás nem kell hozzá.
 * - Alacsony grafika: `data-gfx="low"` a `<html>`-en; sorrend: a felhasználó mentett választása > a telepítő
 *   alapértéke (`window.__aqDefaults.graphics`, a Pi-telepítő teszi a lapra) > Teljes. Automatikus felismerés nincs.
 *   Az induló értéket az `index.html` inline szkriptje villanás nélkül ugyanígy állítja be.
 */

export type GfxMode = "full" | "low";
/** Honnan jön az érvényes grafikai mód: a felhasználó választása, a telepítő alapértéke vagy az alapérték. */
export type GfxSource = "user" | "installer" | "default";

export const STORAGE_GFX = "aqulify_gfx";

function userAgent(): string {
  return typeof navigator !== "undefined" && typeof navigator.userAgent === "string" ? navigator.userAgent : "";
}

/**
 * WebKitGTK (az Aqulify Linux-ablaka, Epiphany, a Pi): a UA-ban van `Linux` vagy `X11` és `AppleWebKit`,
 * de nincs `Chrome/` (Chromium, WebView2) és nincs `Android`. A macOS WKWebView UA-jában `Macintosh` van, ezért
 * nem egyezik.
 */
export function isWebKitGtk(ua: string = userAgent()): boolean {
  return /Linux|X11/.test(ua) && /AppleWebKit/.test(ua) && !/Chrome\//.test(ua) && !/Android/.test(ua);
}

/**
 * Megerősítés (nem feltétel): az `aetherKeepAwake` és az `aetherCloseAck` hídfüggvényt csak a Linux-ablak köti
 * (src/aether_gui_linux.cpp). Csak naplózásra használjuk, a döntés a UA-szabályé.
 */
export function hasLinuxWindowBridge(): boolean {
  if (typeof window === "undefined") return false;
  const w = window as unknown as Record<string, unknown>;
  return typeof w.aetherKeepAwake === "function" || typeof w.aetherCloseAck === "function";
}

function isGfxMode(v: unknown): v is GfxMode {
  return v === "full" || v === "low";
}

/** A felhasználó mentett választása (vagy null, ha nem választott). */
export function readSavedGfx(): GfxMode | null {
  try {
    const raw = localStorage.getItem(STORAGE_GFX);
    return isGfxMode(raw) ? raw : null;
  } catch {
    return null;
  }
}

/** A telepítő alapértéke (`window.__aqDefaults.graphics`), ha a natív rész a lapra tette. */
export function installerGfxDefault(): GfxMode | null {
  if (typeof window === "undefined") return null;
  const g = window.__aqDefaults?.graphics;
  return isGfxMode(g) ? g : null;
}

/** mentett > telepítő > Teljes */
export function resolveGfx(
  saved: GfxMode | null = readSavedGfx(),
  installer: GfxMode | null = installerGfxDefault(),
): { mode: GfxMode; source: GfxSource } {
  if (saved) return { mode: saved, source: "user" };
  if (installer) return { mode: installer, source: "installer" };
  return { mode: "full", source: "default" };
}

export function applyGfxToDocument(mode: GfxMode): void {
  if (typeof document !== "undefined") document.documentElement.setAttribute("data-gfx", mode);
}

export function saveGfx(mode: GfxMode): void {
  try {
    localStorage.setItem(STORAGE_GFX, mode);
  } catch {
    // Privát/korlátozott tárhely: a választás csak erre a munkamenetre érvényes
  }
}

export function currentGfx(): GfxMode {
  if (typeof document !== "undefined" && document.documentElement.getAttribute("data-gfx") === "low") return "low";
  return "full";
}

export function prefersReducedMotion(): boolean {
  return (
    typeof window !== "undefined" &&
    typeof window.matchMedia === "function" &&
    window.matchMedia("(prefers-reduced-motion: reduce)").matches === true
  );
}

/** Lépcsős belépés: nem fut WebKitGTK-n, alacsony grafikánál és csökkentett mozgásnál (DESIGN.md 3.1). */
export function enterAnimationAllowed(ua: string = userAgent()): boolean {
  return !isWebKitGtk(ua) && currentGfx() !== "low" && !prefersReducedMotion();
}

/**
 * Kör alakú témaváltás: csak View Transitions mellett, és nem WebKitGTK-n, alacsony grafikánál vagy csökkentett
 * mozgásnál; ezekben az esetekben azonnali váltás (DESIGN.md 3.1).
 */
export function themeCircleAllowed(ua: string = userAgent()): boolean {
  return (
    typeof document !== "undefined" &&
    "startViewTransition" in document &&
    !isWebKitGtk(ua) &&
    currentGfx() !== "low" &&
    !prefersReducedMotion()
  );
}
