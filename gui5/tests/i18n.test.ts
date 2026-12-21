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

      const retired = translate(lang, "ui5.classicRetired");
      expect(retired.length).toBeGreaterThan(5);
      expect(retired).not.toBe("ui5.classicRetired");

      // Az index.html indulási őre ezeket a gui_i18n.js-ből olvassa (translate nélkül)
      for (const k of ["ui5.startFailTitle", "ui5.startFailBody", "ui5.startFailReload"]) {
        expect(translate(lang, k)).not.toBe(k);
      }
      // A megszűnt régi felület kulcsai nincsenek többé
      expect(translate(lang, "ui5.backToClassic")).toBe("ui5.backToClassic");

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

  it("B-05: az automatikus profilváltó 5 kulcsa mind a 23 nyelven megvan, és a gui5/src összes t() kulcsa létezik", () => {
    const b05Keys = [
      "profile.enableLabel",
      "profile.headphonesLabel",
      "profile.speakersLabel",
      "profile.usbDacLabel",
      "profile.unassigned",
    ];
    for (const lang of LANG_CODES) {
      for (const k of b05Keys) {
        const val = translate(lang, k);
        expect(val, `${lang}:${k}`).not.toBe(k);
        expect(val.length, `${lang}:${k}`).toBeGreaterThan(1);
      }
    }

    const huDict = window.AQ_I18N?.hu ?? {};
    const srcRoot = path.resolve(process.cwd(), "src");
    const missing: string[] = [];
    const walk = (dir: string) => {
      for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name);
        if (entry.isDirectory()) {
          walk(full);
        } else if (entry.name.endsWith(".ts") || entry.name.endsWith(".tsx")) {
          const text = fs.readFileSync(full, "utf8");
          const re = /\bt\(\s*"([a-zA-Z0-9_.-]+)"/g;
          let m: RegExpExecArray | null;
          while ((m = re.exec(text)) !== null) {
            const key = m[1]!;
            if (!(key in huDict)) {
              missing.push(`${entry.name}: ${key}`);
            }
          }
        }
      }
    };
    walk(srcRoot);
    expect(missing).toEqual([]);
  });
});
