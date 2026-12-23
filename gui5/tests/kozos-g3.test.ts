import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";

/**
 * G3 (asztali újradizájn, közös elemek): egész pixeles betűskála, három gombhangsúly (kiemelt / alap / halk),
 * levágó felirat a gombokban levágott betűalj nélkül, a Preamp-sorban jól elváló értékforrás.
 * A stíluslap és a forrás szerződését ellenőrzi; a tényleges kinézetet az élő mérés (kigyujto.mjs --meres) méri.
 */

const gyoker = path.resolve(__dirname, "..");
const olvas = (rel: string) => fs.readFileSync(path.join(gyoker, rel), "utf8");

function fajlok(dir: string, ki: string[] = []): string[] {
  for (const e of fs.readdirSync(path.join(gyoker, dir), { withFileTypes: true })) {
    const rel = `${dir}/${e.name}`;
    if (e.isDirectory()) fajlok(rel, ki);
    else if (/\.(tsx|ts|css)$/.test(e.name)) ki.push(rel);
  }
  return ki;
}

/** Egy szabály törzse a pontos szelektor alapján (az első előfordulás). */
function torzs(css: string, szelektor: string): string {
  const i = css.indexOf(`\n${szelektor} {`);
  expect(i, szelektor).toBeGreaterThanOrEqual(0);
  return css.slice(i, css.indexOf("\n}", i));
}

describe("G3 – közös elemek", () => {
  const css = olvas("src/styles/app.css").replace(/\r\n/g, "\n");
  const tokens = olvas("src/styles/tokens.css");

  it("betűskála: egész pixelek, fél pixeles betűméret sehol", () => {
    const skala: Array<[string, string]> = [
      ["--fs-2xs", "10px"],
      ["--fs-xs", "11px"],
      ["--fs-sm", "12px"],
      ["--fs-base", "13px"],
      ["--fs-h", "14px"],
      ["--fs-md", "15px"],
    ];
    for (const [nev, ertek] of skala) expect(tokens, nev).toContain(`${nev}: ${ertek};`);
    const hibak: string[] = [];
    for (const rel of fajlok("src")) {
      const s = olvas(rel);
      for (const m of s.matchAll(/text-\[\d+\.\d+px\]|font-size:\s*\d+\.\d+px/g)) hibak.push(`${rel}: ${m[0]}`);
    }
    expect(hibak).toEqual([]);
  });

  it("térköz-lépcsők és a levágó feliratok sormagassága tokenben", () => {
    const lepcsok: Array<[string, string]> = [
      ["--sp-1", "4px"],
      ["--sp-2", "8px"],
      ["--sp-3", "12px"],
      ["--sp-4", "16px"],
      ["--lh-clip", "1.35"],
    ];
    for (const [nev, ertek] of lepcsok) expect(tokens, nev).toContain(`${nev}: ${ertek};`);
  });

  it("levágó felirat gombban: a sormagasság nem 1 (a lenyúló betűk alja megmarad)", () => {
    expect(torzs(css, ".aq-btn")).toContain("line-height: 1;");
    expect(torzs(css, ".aq-btn .truncate")).toContain("line-height: var(--lh-clip);");
  });

  it("halk gomb: fém nélkül marad, bekapcsolva halvány kiemelés (nem kitöltés)", () => {
    // a fém recept kizárja a halk gombot
    expect(css).toContain('[data-btn="metal"] .aq-btn:not(.aq-btn-ghost)');
    const be = torzs(css, '.aq-btn-ghost:is([aria-pressed="true"], [data-on="true"], .aq-btn-active)');
    expect(be).toContain("background-color: color-mix(in oklab, var(--accent) 13%, var(--card-bg));");
    expect(be).toContain("font-weight: 600;");
    expect(be).not.toMatch(/background(-color)?: var\(--accent\)/);
  });

  it("a ritkán használt eszközgombok halkak, és megvan a feliratuk", () => {
    const compare = olvas("src/views/sound/CompareCurves.tsx");
    expect(compare.match(/className="aq-btn aq-btn-ghost aq-eq-ctl-sm"/g)?.length).toBe(2);
    expect(compare).not.toMatch(/compareDiffMode \? "aq-btn-primary"/);
    expect(compare).toMatch(/aria-pressed=\{compareDiffMode\}/);
    const wf = olvas("src/views/sound/WaterfallCanvas.tsx");
    expect(wf).toMatch(/className="aq-btn aq-btn-ghost"\s+title=\{t\("strip\.flowTitle"\)\}/);
    expect(wf).toContain('<Popover.Trigger className="aq-btn aq-btn-ghost" data-testid="btn-wf-settings">');
    expect(wf).toMatch(/aria-label=\{t\("strip\.keystoneReset"\)\}[\s\S]{0,300}<span>\{t\("zoom\.reset"\)\}<\/span>/);
  });

  it("Preamp-sor: az érték forrása saját címke, térközzel az egységtől és az Auto gombtól", () => {
    const forras = torzs(css, ".aq-preamp-origin");
    expect(forras).toContain("border: var(--stroke) solid");
    expect(forras).toContain("margin-inline: 6px 2px;");
    expect(forras).toContain("padding: 0 7px;");
    expect(torzs(css, ".aq-preamp-auto")).toContain("margin-inline-start: 8px;");
  });
});
