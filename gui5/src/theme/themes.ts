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

/** Régi téma-azonosítók (rams-*) migrációja precizio-* névre, érvénytelen értékek fallbackje */
export function normalizeThemePreference(raw: string | null | undefined): ThemePreference {
  if (!raw) return "obsidian-dark";
  if (raw === "rams-dark") return "precizio-dark";
  if (raw === "rams-light") return "precizio-light";
  if (raw === "system") return "system";
  if (CONCRETE_SET.has(raw)) return raw as ConcreteThemeId;
  return "obsidian-dark";
}

export function resolveConcreteTheme(pref: ThemePreference): ConcreteThemeId {
  if (pref === "system") {
    const prefersLight =
      typeof window !== "undefined" &&
      typeof window.matchMedia === "function" &&
      window.matchMedia("(prefers-color-scheme: light)").matches;
    return prefersLight ? "obsidian-light" : "obsidian-dark";
  }
  return pref;
}

export function readStoredTheme(): ThemePreference {
  try {
    const raw = localStorage.getItem(STORAGE_THEME);
    const normalized = normalizeThemePreference(raw);
    if (raw && raw !== normalized) {
      localStorage.setItem(STORAGE_THEME, normalized);
    }
    return normalized;
  } catch {
    return "obsidian-dark";
  }
}

export function applyThemeToDocument(pref: ThemePreference, persist = true): ConcreteThemeId {
  const concrete = resolveConcreteTheme(pref);
  if (typeof document !== "undefined") {
    document.documentElement.setAttribute("data-theme", concrete);
  }
  if (persist) {
    try {
      localStorage.setItem(STORAGE_THEME, pref);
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
