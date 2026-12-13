import { beforeEach, describe, expect, it, vi } from "vitest";
import {
  THEME_OPTIONS,
  applyButtonStyleToDocument,
  applyThemeToDocument,
  nextToggleTheme,
  normalizeThemePreference,
  readStoredFamily,
  readStoredTheme,
  resolveConcreteTheme,
  themeFamilyOf,
  toggleStateOf,
  toStorageThemeValue,
} from "./themes";

describe("témarendszer és 4.0 béta-kompatibilitás", () => {
  beforeEach(() => {
    localStorage.clear();
    document.documentElement.removeAttribute("data-theme");
    document.documentElement.removeAttribute("data-btn");
    delete window.aetherSetTheme;
    delete window.webkit;
  });

  it("mind a 9 témacsalád sötét és világos változata (18 téma) szerepel (DESIGN.md 2.0)", () => {
    expect(THEME_OPTIONS).toHaveLength(18);
    const ids = new Set<string>(THEME_OPTIONS.map((t) => t.id));
    for (const fam of [
      "obsidian",
      "studio",
      "precizio",
      "sapphire",
      "british",
      "ametiszt",
      "dune",
      "laguna",
      "moha",
    ]) {
      expect(ids.has(`${fam}-dark`)).toBe(true);
      expect(ids.has(`${fam}-light`)).toBe(true);
    }
  });

  it("az új témák mentve, visszaolvasva és a dokumentumon is a saját nevükön szerepelnek", () => {
    for (const id of ["ametiszt-dark", "dune-light", "laguna-dark", "moha-light"] as const) {
      localStorage.setItem("aqulify_theme", id);
      expect(readStoredTheme()).toBe(id);
      applyThemeToDocument(id, true);
      expect(document.documentElement.getAttribute("data-theme")).toBe(id);
      expect(localStorage.getItem("aqulify_theme")).toBe(id);
    }
  });

  it("témaváltó: sötét → világos → rendszer → sötét, a családon belül", () => {
    expect(nextToggleTheme("laguna-dark", "laguna")).toBe("laguna-light");
    expect(nextToggleTheme("laguna-light", "laguna")).toBe("system");
    expect(nextToggleTheme("system", "laguna")).toBe("laguna-dark");
    expect(nextToggleTheme("precizio-light", "precizio")).toBe("system");
    expect(toggleStateOf("system")).toBe("system");
    expect(toggleStateOf("moha-light")).toBe("light");
    expect(toggleStateOf("dune-dark")).toBe("dark");
    expect(themeFamilyOf("ametiszt-light")).toBe("ametiszt");
  });

  it("alapértelmezett a system, és system/dark/light a 4.0 szerint studio-*-ra oldódik fel", () => {
    expect(readStoredTheme()).toBe("system");
    expect(normalizeThemePreference(null)).toBe("system");
    expect(normalizeThemePreference("dark")).toBe("studio-dark");
    expect(normalizeThemePreference("light")).toBe("studio-light");

    // matchMedia nélküli / sötét környezetben system -> studio-dark
    expect(resolveConcreteTheme("system")).toBe("studio-dark");

    // Világos rendszerpreferencia esetén system -> studio-light
    const origMM = window.matchMedia;
    window.matchMedia = vi.fn().mockReturnValue({ matches: true }) as unknown as typeof window.matchMedia;
    expect(resolveConcreteTheme("system")).toBe("studio-light");
    window.matchMedia = origMM;
  });

  it("a Rendszer a legutóbb választott családon belül marad, és a 4.x-nek olvasható érték \"system\" marad", () => {
    applyThemeToDocument("dune-light", true);
    expect(localStorage.getItem("aqulify_theme_family")).toBe("dune");
    expect(readStoredFamily()).toBe("dune");
    expect(applyThemeToDocument("system", true)).toBe("dune-dark");
    expect(localStorage.getItem("aqulify_theme")).toBe("system");
    // a Rendszer nem írja felül a családot
    expect(localStorage.getItem("aqulify_theme_family")).toBe("dune");

    const origMM = window.matchMedia;
    window.matchMedia = vi.fn().mockReturnValue({ matches: true }) as unknown as typeof window.matchMedia;
    expect(resolveConcreteTheme("system")).toBe("dune-light");
    window.matchMedia = origMM;

    // ismeretlen családnév → Stúdió (4.0 szerinti alap)
    localStorage.setItem("aqulify_theme_family", "nincs-ilyen");
    expect(readStoredFamily()).toBe("studio");
    expect(resolveConcreteTheme("system")).toBe("studio-dark");
  });

  it("béta alatt rams-* olvasáskor belsőleg precizio-*, de a localStorage értéke rams-* marad", () => {
    localStorage.setItem("aqulify_theme", "rams-light");
    expect(readStoredTheme()).toBe("precizio-light");
    // Olvasás közben NEM írja át a tárhelyet!
    expect(localStorage.getItem("aqulify_theme")).toBe("rams-light");

    // Íráskor is rams-* néven tárol, hogy a 4.0 ugyanazt lássa visszaváltáskor
    applyThemeToDocument("precizio-dark", true);
    expect(document.documentElement.getAttribute("data-theme")).toBe("precizio-dark");
    expect(localStorage.getItem("aqulify_theme")).toBe("rams-dark");

    expect(toStorageThemeValue("precizio-light")).toBe("rams-light");
    expect(toStorageThemeValue("obsidian-dark")).toBe("obsidian-dark");
    expect(toStorageThemeValue("system")).toBe("system");
  });

  it("a régi 10 téma + system oda-vissza kompatibilis a régi 4.0 tárhellyel", () => {
    const legacyPairs: Array<[string, string]> = [
      ["system", "system"],
      ["obsidian-dark", "obsidian-dark"],
      ["obsidian-light", "obsidian-light"],
      ["studio-dark", "studio-dark"],
      ["studio-light", "studio-light"],
      ["rams-dark", "precizio-dark"],
      ["rams-light", "precizio-light"],
      ["sapphire-dark", "sapphire-dark"],
      ["sapphire-light", "sapphire-light"],
      ["british-dark", "british-dark"],
      ["british-light", "british-light"],
    ];

    for (const [legacyStored, internalPref] of legacyPairs) {
      localStorage.setItem("aqulify_theme", legacyStored);
      const readBack = readStoredTheme();
      expect(readBack).toBe(internalPref);
      // Mentés után a localStorage pontosan a régi 4.0 értéket tartalmazza
      applyThemeToDocument(readBack, true);
      expect(localStorage.getItem("aqulify_theme")).toBe(legacyStored);
    }
  });

  it("szinkronizálja a natív téma hidat Windows/Linux és macOS alatt is", () => {
    const winHook = vi.fn();
    window.aetherSetTheme = winHook;
    applyThemeToDocument("studio-light");
    expect(document.documentElement.getAttribute("data-theme")).toBe("studio-light");
    expect(winHook).toHaveBeenCalledWith("light");

    delete window.aetherSetTheme;
    const macPost = vi.fn();
    window.webkit = { messageHandlers: { aetherTheme: { postMessage: macPost } } };
    applyThemeToDocument("british-dark");
    expect(document.documentElement.getAttribute("data-theme")).toBe("british-dark");
    expect(macPost).toHaveBeenCalledWith("dark");
  });

  it("beállítja és elmenti a gombstílust (metal / flat)", () => {
    applyButtonStyleToDocument("flat");
    expect(document.documentElement.getAttribute("data-btn")).toBe("flat");
    expect(localStorage.getItem("aqulify_btn_style")).toBe("flat");

    applyButtonStyleToDocument("metal");
    expect(document.documentElement.getAttribute("data-btn")).toBe("metal");
    expect(localStorage.getItem("aqulify_btn_style")).toBe("metal");
  });
});
