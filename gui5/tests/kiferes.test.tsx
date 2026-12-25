/**
 * A fordítások kiférése (2026-12-25):
 * - héber: az előjel és a mértékegység balról jobbra marad; a szabály egy helyen él (i18n/bidi.ts és styles/rtl.css);
 * - az EQ-fejléc annyira tömörödik, amennyire az egy sorhoz kell, és a nevek megmaradnak.
 * A jsdom nem számol elrendezést: a tényleges helyeket böngészős mérés ellenőrzi (a leadás jelentésében).
 */
import { execFileSync } from "node:child_process";
import fs from "node:fs";
import path from "node:path";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { translate } from "@/i18n";
import { isolateNumbers, withoutBidiMarks } from "@/i18n/bidi";
import { fitHeader } from "@/views/sound/useHeaderFit";

/** Látható jelölés a próbához: [ ] a balról jobbra zárt rész, R az elejére tett héber irányjel. */
const show = (s: string) => s.replace(/\u2066/g, "[").replace(/\u2069/g, "]").replace(/\u200f/g, "R");

describe("héber számok", () => {
  it("az előjeles és a mértékegységes szám egyben, balról jobbra áll", () => {
    expect(show(isolateNumbers("נדרש -3.5 dB לפחות"))).toBe("נדרש [-3.5 dB] לפחות");
    expect(show(isolateNumbers("קצב 48 kHz, מרווח −10 dB"))).toBe("קצב [48 kHz], מרווח [−10 dB]");
    expect(show(isolateNumbers("(+4,0 dB)"))).toBe("([+4,0 dB])");
  });

  it("a héber előtag kötőjele nem előjel, a puszta szám érintetlen, a már zárt rész nem kap második jelet", () => {
    expect(show(isolateNumbers("מעל כ-300 Hz"))).toBe("מעל כ-[300 Hz]");
    expect(show(isolateNumbers("כ-3 נקודות"))).toBe("כ-3 נקודות");
    expect(show(isolateNumbers("10 / 10 פעילים"))).toBe("10 / 10 פעילים");
    const once = isolateNumbers("רמה -3 dB");
    expect(isolateNumbers(once)).toBe(once);
  });

  it("latin betűvel kezdődő héber mondat iránya héber marad; a tárolt névbe nem kerül irányjel", () => {
    expect(show(isolateNumbers("EQ כבוי"))).toBe("REQ כבוי");
    expect(show(isolateNumbers("-3 dB מדוד"))).toBe("[-3 dB] מדוד");
    expect(isolateNumbers("Preamp")).toBe("Preamp");
    expect(withoutBidiMarks(isolateNumbers("IR חדר, -3 dB"))).toBe("IR חדר, -3 dB");
  });

  it("csak a héber fordítás kap jelet", () => {
    window.AQ_I18N = { he: { proba: "רמה {v} dB" }, hu: { proba: "szint {v} dB" } } as never;
    expect(show(translate("he", "proba", { v: "-3" }))).toBe("רמה [-3 dB]");
    expect(translate("hu", "proba", { v: "-3" })).toBe("szint -3 dB");
  });

  it("a stíluslap a szövegre, a vászonra és az SVG-re is hat; az igazítás nem a tartalom irányát követi", () => {
    const css = fs.readFileSync(path.resolve(process.cwd(), "src/styles/rtl.css"), "utf8");
    expect(css).toMatch(/:root\[dir="rtl"\] body \* \{\s*unicode-bidi: plaintext;/);
    expect(css).toMatch(/:root\[dir="rtl"\] :is\(canvas, svg\) \{\s*direction: ltr;/);
    // új `text-align: start / end` héberül a szám irányába ugrana: a közös változó kell
    const files = execFileSync("git", ["ls-files", "-co", "--exclude-standard", "src/*.css"], { encoding: "utf8" }).trim().split("\n");
    expect(files.length).toBeGreaterThan(5);
    for (const f of files) expect(fs.readFileSync(f, "utf8"), f).not.toMatch(/text-align:\s*(start|end);/);
  });
});

describe("EQ-fejléc: a legkisebb elegendő tömörítés", () => {
  let header: HTMLElement;
  /** Kitalált elrendezés: a fejléc a megadott fokozattól fér el egy sorban. */
  const layout = (fitsFrom: number, width = 1038) => {
    Object.defineProperty(header, "clientWidth", { configurable: true, value: width });
    vi.spyOn(HTMLElement.prototype, "getBoundingClientRect").mockImplementation(function (this: HTMLElement) {
      const second = this.classList.contains("menu") && Number(header.dataset.tight ?? 0) < fitsFrom;
      const top = second ? 30 : 0;
      return { top, bottom: top + 24, width: 50 } as DOMRect;
    });
  };
  beforeEach(() => {
    header = document.createElement("div");
    header.innerHTML = '<div class="aq-eq-header-main"><i></i></div><div class="aq-eq-header-menus"><b class="menu"></b></div>';
  });
  afterEach(() => vi.restoreAllMocks());

  it("ami elfér, nem tömörödik; ami nem, csak a szükséges fokozatig", () => {
    for (const level of [0, 1, 2, 3]) {
      layout(level);
      fitHeader(header);
      expect(header.dataset.tight ?? "0").toBe(String(level));
    }
  });

  it("ha semmi nem elég, vagy a fejléc keskeny, a teljes feliratok maradnak", () => {
    layout(9);
    fitHeader(header);
    expect(header.dataset.tight).toBeUndefined();
    layout(2, 778);
    fitHeader(header);
    expect(header.dataset.tight).toBeUndefined();
  });
});
