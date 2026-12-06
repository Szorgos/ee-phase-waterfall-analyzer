import { beforeEach, describe, expect, it, vi } from "vitest";
import {
  THEME_OPTIONS,
  applyButtonStyleToDocument,
  applyThemeToDocument,
  normalizeThemePreference,
  readStoredTheme,
} from "./themes";

describe("témarendszer és migráció", () => {
  beforeEach(() => {
    localStorage.clear();
    document.documentElement.removeAttribute("data-theme");
    document.documentElement.removeAttribute("data-btn");
    delete window.aetherSetTheme;
    delete window.webkit;
  });

  it("mind az 5 témacsalád sötét és világos változata (10 téma) szerepel", () => {
    expect(THEME_OPTIONS).toHaveLength(10);
    const ids = new Set<string>(THEME_OPTIONS.map((t) => t.id));
    for (const fam of ["obsidian", "studio", "precizio", "sapphire", "british"]) {
      expect(ids.has(`${fam}-dark`)).toBe(true);
      expect(ids.has(`${fam}-light`)).toBe(true);
    }
  });

  it("migrálja a régi rams-* azonosítókat precizio-* névre", () => {
    expect(normalizeThemePreference("rams-dark")).toBe("precizio-dark");
    expect(normalizeThemePreference("rams-light")).toBe("precizio-light");

    localStorage.setItem("aqulify_theme", "rams-light");
    expect(readStoredTheme()).toBe("precizio-light");
    expect(localStorage.getItem("aqulify_theme")).toBe("precizio-light");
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
