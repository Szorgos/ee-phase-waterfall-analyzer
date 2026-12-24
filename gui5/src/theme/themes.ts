import { syncNativeTheme } from "@/ws/nativeBridge";
import { themeCircleAllowed } from "@/utils/hostEnv";

/** 2.0: 9 család × sötét/világos = 18 téma (DESIGN.md 5. pont). */
export type ThemeFamily =
  | "obsidian"
  | "studio"
  | "precizio"
  | "sapphire"
  | "british"
  | "ametiszt"
  | "dune"
  | "laguna"
  | "moha";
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
  { id: "ametiszt-dark", family: "ametiszt", mode: "dark", i18nKey: "theme.ametisztDark" },
  { id: "dune-dark", family: "dune", mode: "dark", i18nKey: "theme.duneDark" },
  { id: "laguna-dark", family: "laguna", mode: "dark", i18nKey: "theme.lagunaDark" },
  { id: "moha-dark", family: "moha", mode: "dark", i18nKey: "theme.mohaDark" },
  { id: "obsidian-light", family: "obsidian", mode: "light", i18nKey: "theme.obsidianLight" },
  { id: "studio-light", family: "studio", mode: "light", i18nKey: "theme.studioLight" },
  { id: "precizio-light", family: "precizio", mode: "light", i18nKey: "theme.precizioLight" },
  { id: "sapphire-light", family: "sapphire", mode: "light", i18nKey: "theme.sapphireLight" },
  { id: "british-light", family: "british", mode: "light", i18nKey: "theme.britishLight" },
  { id: "ametiszt-light", family: "ametiszt", mode: "light", i18nKey: "theme.ametisztLight" },
  { id: "dune-light", family: "dune", mode: "light", i18nKey: "theme.duneLight" },
  { id: "laguna-light", family: "laguna", mode: "light", i18nKey: "theme.lagunaLight" },
  { id: "moha-light", family: "moha", mode: "light", i18nKey: "theme.mohaLight" },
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

/**
 * A „Rendszer” állás ennek a családnak a sötét/világos változatát mutatja (DESIGN.md 2.0: „rendszer a családon
 * belül”). Külön kulcs, mert az `aqulify_theme` értéke "system" marad, amit a 4.x felület is olvas (nála Stúdió).
 */
const STORAGE_FAMILY = "aqulify_theme_family";
const FAMILY_SET = new Set<string>(THEME_OPTIONS.map((t) => t.family));

/** A „Rendszer” állás családja; hiányzó vagy ismeretlen érték esetén a 4.0 szerinti Stúdió. */
export function readStoredFamily(): ThemeFamily {
  try {
    const raw = localStorage.getItem(STORAGE_FAMILY);
    if (raw && FAMILY_SET.has(raw)) return raw as ThemeFamily;
  } catch {
    // Privát/korlátozott tárhely esetén az alapértelmezett család marad
  }
  return "studio";
}

/** "system" feloldása: a legutóbb választott család (alapból Stúdió, mint a 4.0-ban) a rendszer sötét/világos módjában */
export function resolveConcreteTheme(pref: ThemePreference, family: ThemeFamily = readStoredFamily()): ConcreteThemeId {
  if (pref === "system") {
    const prefersLight =
      typeof window !== "undefined" &&
      typeof window.matchMedia === "function" &&
      window.matchMedia("(prefers-color-scheme: light)").matches;
    return prefersLight ? `${family}-light` : `${family}-dark`;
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
      if (pref !== "system") localStorage.setItem(STORAGE_FAMILY, themeFamilyOf(pref));
    } catch {
      // Privát/korlátozott tárhely esetén figyelmen kívül hagyható
    }
  }
  const mode: ThemeMode = concrete.endsWith("-light") ? "light" : "dark";
  syncNativeTheme(mode);
  return concrete;
}

/** A konkrét téma családja. */
export function themeFamilyOf(id: ConcreteThemeId): ThemeFamily {
  return id.slice(0, id.lastIndexOf("-")) as ThemeFamily;
}

/**
 * A felső sáv témaváltójának következő állapota (DESIGN.md 2. és 7. pont): sötét → világos → rendszer → sötét,
 * a témacsaládon belül. A „Rendszer” után a legutóbb választott család sötét változata jön.
 */
export function nextToggleTheme(pref: ThemePreference, lastFamily: ThemeFamily): ThemePreference {
  if (pref === "system") return `${lastFamily}-dark`;
  const family = themeFamilyOf(pref);
  return pref.endsWith("-dark") ? `${family}-light` : "system";
}

/** A témaváltó felirataihoz: melyik állapotot mutatja egy preferencia (sötét / világos / rendszer). */
export function toggleStateOf(pref: ThemePreference): "dark" | "light" | "system" {
  if (pref === "system") return "system";
  return pref.endsWith("-light") ? "light" : "dark";
}

interface ViewTransitionLike {
  ready: Promise<void>;
}

/**
 * Témaváltás a gombtól induló kör alakú áttűnéssel (aqulify-temavalto skill, DESIGN.md 3.1). Tartalék: azonnali
 * váltás WebKitGTK-n, View Transitions nélkül, alacsony grafikánál és csökkentett mozgásnál. Az `apply` a meglévő
 * út (`setThemePref` → `applyThemeToDocument` + `syncNativeTheme`); WS-üzenet nincs.
 * Visszaadja, hogy kör alakú áttűnéssel ment-e (a tesztek ezt ellenőrzik).
 */
export function switchThemeWithTransition(apply: () => void, from?: HTMLElement | null): boolean {
  if (!themeCircleAllowed()) {
    apply();
    return false;
  }
  const doc = document as unknown as { startViewTransition: (cb: () => void) => ViewTransitionLike };
  const r = from?.getBoundingClientRect();
  const x = r ? r.left + r.width / 2 : window.innerWidth - 40;
  const y = r ? r.top + r.height / 2 : 24;
  const radius = Math.hypot(Math.max(x, window.innerWidth - x), Math.max(y, window.innerHeight - y));
  let vt: ViewTransitionLike;
  try {
    vt = doc.startViewTransition(apply);
  } catch {
    apply();
    return false;
  }
  const dur = Number.parseFloat(getComputedStyle(document.documentElement).getPropertyValue("--dur-theme")) || 420;
  vt.ready
    .then(() => {
      document.documentElement.animate(
        { clipPath: [`circle(0px at ${x}px ${y}px)`, `circle(${radius}px at ${x}px ${y}px)`] },
        { duration: dur, easing: "cubic-bezier(0.2, 0, 0, 1)", pseudoElement: "::view-transition-new(root)" },
      );
    })
    .catch(() => {
      // Ha az áttűnés megszakad, a téma már érvényes (az apply lefutott)
    });
  return true;
}

/** A lapos gomb az alap (G3b); a fém csak annál marad, aki kifejezetten azt választotta és elmentette. */
export function readStoredButtonStyle(): ButtonStyle {
  try {
    return localStorage.getItem(STORAGE_BTN) === "metal" ? "metal" : "flat";
  } catch {
    return "flat";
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
