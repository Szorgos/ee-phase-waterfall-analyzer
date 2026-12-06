import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { beforeAll, beforeEach, describe, expect, it } from "vitest";
import {
  LANG_CODES,
  LANG_LIST,
  applyLangToDocument,
  isRtlLang,
  stripLeadingDecorativeSymbol,
  translate,
} from "../src/i18n/index";

describe("i18n és RTL támogatás (gui_i18n.js közös forrásból)", () => {
  beforeAll(() => {
    const i18nJsPath = path.resolve(process.cwd(), "../gui_i18n.js");
    const code = fs.readFileSync(i18nJsPath, "utf8");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(code, sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  });

  beforeEach(() => {
    localStorage.clear();
    document.documentElement.setAttribute("dir", "ltr");
    document.documentElement.setAttribute("lang", "hu");
  });

  it("mind a 23 nyelv megvan és tartalmazza az 5.0 kulcsokat", () => {
    expect(LANG_CODES).toHaveLength(23);
    expect(LANG_LIST).toHaveLength(23);

    for (const lang of LANG_CODES) {
      const ver = translate(lang, "ui5.engineVersion", { ver: "4.0.2" });
      expect(ver).toContain("4.0.2");
      expect(ver).not.toBe("ui5.engineVersion");

      const back = translate(lang, "ui5.backToClassic");
      expect(back.length).toBeGreaterThan(2);
      expect(back).not.toBe("ui5.backToClassic");

      const fallbackNotice = translate(lang, "ui5.fallbackNotice");
      expect(fallbackNotice.length).toBeGreaterThan(5);
      expect(fallbackNotice).not.toBe("ui5.fallbackNotice");

      const precizio = translate(lang, "theme.precizioDark");
      expect(precizio).not.toBe("theme.precizioDark");

      const npNothing = translate(lang, "np.nothing");
      expect(npNothing).not.toBe("np.nothing");

      const libAlbums = translate(lang, "lib.albums");
      expect(libAlbums).not.toBe("lib.albums");
    }
  });

  it("héber nyelvnél dir=rtl-t állít, más nyelvnél dir=ltr-t", () => {
    expect(isRtlLang("he")).toBe(true);
    expect(isRtlLang("hu")).toBe(false);

    applyLangToDocument("he");
    expect(document.documentElement.getAttribute("dir")).toBe("rtl");
    expect(document.documentElement.getAttribute("lang")).toBe("he");

    applyLangToDocument("en");
    expect(document.documentElement.getAttribute("dir")).toBe("ltr");
    expect(document.documentElement.getAttribute("lang")).toBe("en");
  });

  it("eltávolítja a vezető dísz-emojikat a témanevekből", () => {
    expect(stripLeadingDecorativeSymbol("📐 Minimalista Precízió (Sötét)")).toBe(
      "Minimalista Precízió (Sötét)"
    );
    expect(stripLeadingDecorativeSymbol("✦ Obsidian Reference (Sötét)")).toBe(
      "Obsidian Reference (Sötét)"
    );
  });
});
