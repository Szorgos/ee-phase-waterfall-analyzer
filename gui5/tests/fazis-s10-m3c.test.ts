/**
 * S10-M3c – „völgyből púp” (a tulajdonos döntése: „Völgyből púp legyen a jel (Javasolt)”), a motor VALÓDI
 * `excess_common` kimenetén (`fixtures/excess-common-b1.json`, b13c: mért csúcs 38 Hz-en, javítható völgyek
 * 50–79 Hz és 106–199 Hz).
 *  - a második völgy feltöltése nem túllógás, akkor sem, ha a sáv alja és az első völgy széle megemelkedik
 *    (a régi, segédvonalhoz mért szabály itt szólt volna);
 *  - púppá töltött völgynél szól, és ott van a sávozás (a görbe és a megemelt csúcsszint között);
 *  - a figyelmeztetés és a súgó szövege számot és irányszót nem tartalmaz.
 */
import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";
import { addedGdMs, evaluatePhaseSmooth, helperLineMs, psBand, PS_WARN, type PhaseSmoothSection } from "@/dsp/phaseSmooth";
import { highlightSpans } from "@/views/measure/phaseSmoothHighlight";
import type { AnalysisExcessCommonResult } from "@/ws/protocol";

const FX = JSON.parse(fs.readFileSync(path.resolve(__dirname, "fixtures/excess-common-b1.json"), "utf8")) as Record<
  string,
  AnalysisExcessCommonResult
>;
const RES = FX.b13c!;
const BAND = psBand(30, 300)!;
const I18N = (lang: string) =>
  JSON.parse(fs.readFileSync(path.resolve(__dirname, `../../i18n/gui/${lang}.json`), "utf8")) as Record<string, string>;

/** Független számolás: a beállítás utáni görbe a mért csúcs helyén, illetve egy frekvencián. */
function previewAt(secs: PhaseSmoothSection[], pred: (f: number) => boolean): { peakLevel: number; maxIn: number } {
  const add = addedGdMs(RES.freq, secs, RES.sr);
  let pk = -1;
  RES.freq.forEach((f, i) => {
    const v = RES.excess_gd_ms[i];
    if (f >= 30 && f <= 300 && typeof v === "number" && (pk < 0 || v > (RES.excess_gd_ms[pk] as number))) pk = i;
  });
  let maxIn = -Infinity;
  RES.freq.forEach((f, i) => {
    const v = RES.excess_gd_ms[i];
    if (pred(f) && typeof v === "number") maxIn = Math.max(maxIn, v + add[i]!);
  });
  return { peakLevel: (RES.excess_gd_ms[pk] as number) + add[pk]!, maxIn };
}

describe("S10-M3c: túllógás csak púppá töltött völgynél (valódi B1-fixtúra)", () => {
  it("a fixtúra a várt: csúcs 38 Hz körül, két javítható völgy", () => {
    const helper = helperLineMs(RES, BAND)!;
    const i = RES.excess_gd_ms.indexOf(helper);
    expect(RES.freq[i]).toBeGreaterThan(36);
    expect(RES.freq[i]).toBeLessThan(40);
    expect(RES.correctable.length).toBe(2);
  });

  it("a második völgy feltöltése nem szól, pedig a sáv alja és az első völgy széle a segédvonal fölé emelkedik", () => {
    const secs = [{ f0: 150, q: 1 }];
    const ev = evaluatePhaseSmooth(RES, secs, BAND);
    expect(ev.warnings).not.toContain("over_helper");
    expect(highlightSpans(RES, secs, BAND).filter((s) => s.kind === "over")).toEqual([]);
    // A régi szabály itt szólt volna: a sáv alja ÉS az első völgy széle (50 Hz) is a segédvonal fölött van
    const helper = helperLineMs(RES, BAND)!;
    expect(previewAt(secs, (f) => f >= 30 && f < 40).maxIn).toBeGreaterThan(helper + PS_WARN.overMs);
    expect(previewAt(secs, (f) => f >= 50.03 && f <= 52).maxIn).toBeGreaterThan(helper + PS_WARN.overMs);
  });

  it("a sáv alji emelkedés önmagában nem szól (szakasz a sáv aljánál, völgyön kívül)", () => {
    const secs = [{ f0: 35, q: 0.7 }];
    const ev = evaluatePhaseSmooth(RES, secs, BAND);
    expect(ev.warnings).not.toContain("over_helper");
    expect(highlightSpans(RES, secs, BAND).filter((s) => s.kind === "over")).toEqual([]);
  });

  it("púppá töltött völgynél szól, és a sávozás a völgyben, a megemelt csúcsszint fölött van", () => {
    const secs = [{ f0: 65, q: 2 }];
    const { peakLevel, maxIn } = previewAt(secs, (f) => f >= 50.03 && f <= 79.42);
    expect(maxIn).toBeGreaterThan(peakLevel + PS_WARN.overMs); // független megerősítés: púp lett
    const ev = evaluatePhaseSmooth(RES, secs, BAND);
    expect(ev.warnings).toContain("over_helper");
    const over = highlightSpans(RES, secs, BAND).filter((s) => s.kind === "over");
    expect(over.length).toBeGreaterThan(0);
    for (const s of over)
      s.x.forEach((f, k) => {
        expect(f >= 50.03 && f <= 79.42).toBe(true);
        expect(s.bottom[k]).toBeCloseTo(peakLevel, 9);
        expect(s.top[k]!).toBeGreaterThan(peakLevel + PS_WARN.overMs);
      });
    expect(over.some((s) => s.x[0]! <= 65 && s.x[s.x.length - 1]! >= 65)).toBe(true);
  });

  it("a szövegek: számot és irányszót nem tartalmaznak; a súgó kimondja a sáv alji emelkedést", () => {
    const hu = I18N("hu");
    const en = I18N("en");
    for (const k of ["phase.smooth.warn.overHelper", "phase.smooth.help.bottomRise", "phase.smooth.help.hatch"]) {
      for (const s of [hu[k]!, en[k]!]) {
        expect(s).toBeTruthy();
        expect(s).not.toMatch(/\d/);
        expect(s).not.toMatch(/\b(növeld|csökkentsd|emeld|vidd|increase|decrease|raise|lower|move)\b/i);
      }
    }
    expect(hu["phase.smooth.warn.overHelper"]).toBe("A beállítás egy mért völgyet a csúcs fölé tölt.");
    expect(hu["phase.smooth.help.bottomRise"]).toMatch(/velejárója/);
  });
});
