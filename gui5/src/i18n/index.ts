// A 23 nyelvű szótárak közös forrása a tools/i18n_build.py által előállított gui_i18n.js (window.AQ_I18N).
// Így nincs 2,5 MB-os duplikáció a telepítőben, és a gui5/dist/app.js tömörítve < 100 KB marad.

import { isolateNumbers } from "./bidi";

export const LANG_CODES = [
  "hu", "en", "es", "fr", "zh", "de", "it", "nl", "pl", "ru",
  "pt", "ro", "el", "tr", "fi", "da", "nb", "sv", "he", "ja",
  "ko", "cs", "uk",
] as const;

export type LangCode = (typeof LANG_CODES)[number];

export interface LangMeta {
  code: LangCode;
  nativeName: string;
  rtl?: boolean;
}

export const LANG_LIST: readonly LangMeta[] = [
  { code: "hu", nativeName: "Magyar" },
  { code: "en", nativeName: "English" },
  { code: "de", nativeName: "Deutsch" },
  { code: "es", nativeName: "Español" },
  { code: "fr", nativeName: "Français" },
  { code: "it", nativeName: "Italiano" },
  { code: "nl", nativeName: "Nederlands" },
  { code: "pl", nativeName: "Polski" },
  { code: "cs", nativeName: "Čeština" },
  { code: "pt", nativeName: "Português" },
  { code: "ro", nativeName: "Română" },
  { code: "ru", nativeName: "Русский" },
  { code: "uk", nativeName: "Українська" },
  { code: "el", nativeName: "Ελληνικά" },
  { code: "tr", nativeName: "Türkçe" },
  { code: "fi", nativeName: "Suomi" },
  { code: "da", nativeName: "Dansk" },
  { code: "nb", nativeName: "Norsk bokmål" },
  { code: "sv", nativeName: "Svenska" },
  { code: "he", nativeName: "עברית", rtl: true },
  { code: "zh", nativeName: "中文" },
  { code: "ja", nativeName: "日本語" },
  { code: "ko", nativeName: "한국어" },
] as const;

// Minimális vész-visszapótlás arra az esetre, ha a gui_i18n.js valamiért még nem töltődött be
const FALLBACK_EN: Record<string, string> = {
  "view.sound": "Sound",
  "view.library": "Library",
  "nav.cover": "Now Playing",
  "nav.tools": "Tools",
  "nav.settings": "Settings",
  "nav.mainAria": "Main navigation",
  "np.nothing": "Nothing playing",
  "np.queue": "Play queue",
  "np.queueEmpty": "The queue is empty.",
  "np.close": "Close",
  "pref.appearance": "Appearance",
  "pref.btnStyle": "Button style",
  "pref.btnMetal": "Brushed metal",
  "pref.btnFlat": "Flat modern",
  "ui5.interfaceLabel": "5.0 interface",
  "ui5.inspectorToggle": "Side panel",
  "ui5.engineVersion": "Engine v{ver}",
  "ui5.connecting": "Connecting…",
  "ui5.disconnected": "Disconnected",
  "ui5.connected": "Connected",
  "ui5.stagePlaceholder": "This view will be populated in the upcoming phases.",
  "ui5.inspectorPlaceholder": "Parameters of the selected item will appear here.",
  "ui5.themeFamily": "Theme",
  "ui5.language": "Language",
  "ui5.layoutLabel": "Layout",
  "ui5.layoutInspektor": "Side panel",
  "ui5.targetLabel": "Target",
  "ui5.localEngine": "Local engine",
  "preset.modifiedSuffix": " – custom",
  "preset.overLimitNotice": "This profile has {n} EQ bands; the engine applies at most {max} bands (the remaining bands in the profile stay untouched).",
};

const VALID_SET = new Set<string>(LANG_CODES);
const STORAGE_LANG = "aqulify_lang";

export function isValidLang(code: string | null | undefined): code is LangCode {
  return typeof code === "string" && VALID_SET.has(code);
}

export function isRtlLang(lang: LangCode): boolean {
  return lang === "he";
}

export function detectInitialLang(): LangCode {
  try {
    const stored = localStorage.getItem(STORAGE_LANG);
    if (isValidLang(stored)) return stored;
  } catch {
    // Figyelmen kívül hagyható
  }
  if (typeof navigator !== "undefined" && navigator.language) {
    const base = navigator.language.split(/[-_]/)[0]?.toLowerCase();
    if (isValidLang(base)) return base;
  }
  return "en";
}

export function applyLangToDocument(lang: LangCode, persist = true): void {
  if (typeof document !== "undefined") {
    document.documentElement.setAttribute("lang", lang);
    document.documentElement.setAttribute("dir", isRtlLang(lang) ? "rtl" : "ltr");
  }
  if (persist) {
    try {
      localStorage.setItem(STORAGE_LANG, lang);
    } catch {
      // Figyelmen kívül hagyható
    }
  }
}

function getDictionaries(): Record<string, Record<string, string>> | undefined {
  if (typeof window === "undefined") return undefined;
  return window.AQ_I18N;
}

/** Fordítás lekérdezése {kulcs} helyőrző-helyettesítéssel */
export function translate(
  lang: LangCode,
  key: string,
  vars?: Record<string, string | number>
): string {
  const dicts = getDictionaries();
  let text =
    dicts?.[lang]?.[key] ??
    dicts?.en?.[key] ??
    dicts?.hu?.[key] ??
    FALLBACK_EN[key] ??
    key;
  if (vars) {
    for (const [k, v] of Object.entries(vars)) {
      text = text.replaceAll(`{${k}}`, String(v));
    }
  }
  return isRtlLang(lang) ? isolateNumbers(text) : text;
}

/** A 4.0-s témanevek elején lévő dísz-emojik eltávolítása a Konzol irányhoz (nincs emoji ikon helyett) */
export function stripLeadingDecorativeSymbol(label: string): string {
  return label.replace(/^[^\p{L}\p{N}]+/u, "").trim();
}

/**
 * Biztosítja, hogy a közös gui_i18n.js be legyen töltve akkor is, ha a gui5/dist/index.html
 * közvetlenül a forrásfa alól (../../gui_i18n.js) nyílik meg, nem telepített gui/gui5/ mappából.
 */
export function ensureDictionariesLoaded(): Promise<void> {
  if (typeof window === "undefined" || window.AQ_I18N) {
    return Promise.resolve();
  }
  return new Promise((resolve) => {
    const candidates = ["../../gui_i18n.js", "../gui_i18n.js"];
    let idx = 0;
    const tryNext = () => {
      if (window.AQ_I18N || idx >= candidates.length) {
        resolve();
        return;
      }
      const script = document.createElement("script");
      script.src = candidates[idx++]!;
      script.onload = () => resolve();
      script.onerror = () => tryNext();
      document.head.appendChild(script);
    };
    tryNext();
  });
}
