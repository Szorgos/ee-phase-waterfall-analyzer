import { syncNativeTheme } from "@/ws/nativeBridge";

export type ThemeFamily = "obsidian" | "studio" | "precizio" | "sapphire" | "british";
export type ThemeMode = "dark" | "light";
export type ConcreteThemeId = `${ThemeFamily}-${ThemeMode}`;
export type ThemePreference = "system" | ConcreteThemeId;
export type ButtonStyle = "metal" | "flat";

export interface ThemeOption {
  id: ConcreteThemeId;
  family: ThemeFamily;
  mode: ThemeMode;
  i18nKey: string;
}

export const THEME_OPTIONS: readonly ThemeOption[] = [
  { id: "obsidian-dark", family: "obsidian", mode: "dark", i18nKey: "theme.obsidianDark" },
  { id: "studio-dark", family: "studio", mode: "dark", i18nKey: "theme.studioDark" },
  { id: "precizio-dark", family: "precizio", mode: "dark", i18nKey: "theme.precizioDark" },
  { id: "sapphire-dark", family: "sapphire", mode: "dark", i18nKey: "theme.sapphireDark" },
  { id: "british-dark", family: "british", mode: "dark", i18nKey: "theme.britishDark" },
  { id: "obsidian-light", family: "obsidian", mode: "light", i18nKey: "theme.obsidianLight" },
  { id: "studio-light", family: "studio", mode: "light", i18nKey: "theme.studioLight" },
  { id: "precizio-light", family: "precizio", mode: "light", i18nKey: "theme.precizioLight" },
  { id: "sapphire-light", family: "sapphire", mode: "light", i18nKey: "theme.sapphireLight" },
  { id: "british-light", family: "british", mode: "light", i18nKey: "theme.britishLight" },
] as const;

const CONCRETE_SET = new Set<string>(THEME_OPTIONS.map((t) => t.id));

const STORAGE_THEME = "aqulify_theme";
const STORAGE_BTN = "aqulify_btn_style";
const STORAGE_LAYOUT = "aqulify_layout";

/**
 * Olvasás a 4.0 initThemeEarly-vel kompatibilisen:
 * - hiányzó / "system" -> "system"
 * - "dark" -> "studio-dark", "light" -> "studio-light"
 * - "rams-dark" -> "precizio-dark", "rams-light" -> "precizio-light" (csak belső név, a tárhelyet nem írja át)
 */
export function normalizeThemePreference(raw: string | null | undefined): ThemePreference {
  if (!raw || raw === "system") return "system";
  if (raw === "dark") return "studio-dark";
  if (raw === "light") return "studio-light";
  if (raw === "rams-dark") return "precizio-dark";
  if (raw === "rams-light") return "precizio-light";
  if (CONCRETE_SET.has(raw)) return raw as ConcreteThemeId;
  return "system";
}

/**
 * Béta alatti kompatibilis tárhely-leképezés: a precizio-* belső nevek rams-* néven
 * íródnak a localStorage-be, hogy a 4.0-s felület visszaállításkor ugyanazt a témát kapja.
 * A végleges átírás a 6. fázisban történik.
 */
export function toStorageThemeValue(pref: ThemePreference): string {
  if (pref === "precizio-dark") return "rams-dark";
  if (pref === "precizio-light") return "rams-light";
  return pref;
}

/** "system" feloldása a 4.0-val megegyezően: studio-light / studio-dark */
export function resolveConcreteTheme(pref: ThemePreference): ConcreteThemeId {
  if (pref === "system") {
    const prefersLight =
      typeof window !== "undefined" &&
      typeof window.matchMedia === "function" &&
      window.matchMedia("(prefers-color-scheme: light)").matches;
    return prefersLight ? "studio-light" : "studio-dark";
  }
  return pref;
}

/** A mentett téma olvasása a localStorage módosítása nélkül */
export function readStoredTheme(): ThemePreference {
  try {
    return normalizeThemePreference(localStorage.getItem(STORAGE_THEME));
  } catch {
    return "system";
  }
}

export function applyThemeToDocument(pref: ThemePreference, persist = true): ConcreteThemeId {
  const concrete = resolveConcreteTheme(pref);
  if (typeof document !== "undefined") {
    document.documentElement.setAttribute("data-theme", concrete);
  }
  if (persist) {
    try {
      localStorage.setItem(STORAGE_THEME, toStorageThemeValue(pref));
    } catch {
      // Privát/korlátozott tárhely esetén figyelmen kívül hagyható
    }
  }
  const mode: ThemeMode = concrete.endsWith("-light") ? "light" : "dark";
  syncNativeTheme(mode);
  return concrete;
}

export function readStoredButtonStyle(): ButtonStyle {
  try {
    return localStorage.getItem(STORAGE_BTN) === "flat" ? "flat" : "metal";
  } catch {
    return "metal";
  }
}

export function applyButtonStyleToDocument(style: ButtonStyle, persist = true): void {
  if (typeof document !== "undefined") {
    document.documentElement.setAttribute("data-btn", style);
  }
  if (persist) {
    try {
      localStorage.setItem(STORAGE_BTN, style);
    } catch {
      // Figyelmen kívül hagyható
    }
  }
}

export function applyLayoutToDocument(layout: string, persist = false): void {
  if (typeof document !== "undefined") {
    document.documentElement.setAttribute("data-layout", layout);
  }
  if (persist) {
    try {
      localStorage.setItem(STORAGE_LAYOUT, layout);
    } catch {
      // Figyelmen kívül hagyható
    }
  }
}
