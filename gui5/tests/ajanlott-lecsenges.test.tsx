/**
 * Ajánlott lecsengés (EBU Tech 3276, ITU-R BS.1116-3, Toole) és a mély hangok zengésének hallhatósági küszöbe
 * (Fazenda, Stephenson, Goldberg 2015): ismert pontok, határértékek, hiányzó térfogat, nem mérhető lecsengés.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import type { AnalysisAcousticsResult, AnalysisBand } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

import { bandDecay, decayAdvice, homeVerdict, referenceBand, studioAtShortest, studioCheck, studioDecay, studioLimits } from "@/dsp/decayAdvice";
import { decayAudibility, decayThreshold } from "@/dsp/decayAudibility";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { DecayAdviceCard } from "@/views/measure/DecayAdviceCard";
import { readMeasurePrefs, useMeasureStore } from "@/views/measure/measureStore";
import { DEFAULT_ROOM_PLAN, planVolume, useRoomPlanStore } from "@/views/measure/roomPlanStore";
import { click, loadI18nAndRo, q } from "./measureHarness";

const FC = [63, 125, 250, 500, 1000, 2000, 4000, 8000];
const decay = (s: number | null) =>
  s === null ? { status: "low_inr" as const, s: null, r: null, xi: null } : { status: "ok" as const, s, r: -0.99, xi: 1 };
const result = (s: Array<number | null>) =>
  ({
    type: "analysis_result",
    kind: "acoustics",
    bands: "octave",
    items: FC.map((fc, i) => ({ fc, t20: decay(s[i]!), t30: decay(s[i]!) }) as AnalysisBand),
  }) as AnalysisAcousticsResult;
const t = (k: string, v?: Record<string, string | number>) => translate("hu", k, v);

describe("ajánlott lecsengés: számok", () => {
  it("stúdió célérték a térfogatból: 100 m³ → 0,25 s; 54 m³ → 0,20 s; 30 m³ → 0,20 s; 600 m³ → 0,40 s", () => {
    expect(studioDecay(30)).toBe(0.2);
    expect(studioDecay(600)).toBe(0.4);
    expect([30, 51, 52, 100].map(studioAtShortest)).toEqual([true, true, false, false]);
    expect(studioDecay(100)).toBeCloseTo(0.25, 9);
    expect(studioDecay(54)).toBeCloseTo(0.2036, 3);
    expect(studioDecay(20)).toBe(0.2);
    expect(studioDecay(1000)).toBe(0.4);
  });

  it("tűrés: 63 Hz-en +0,3 s alsó határ nélkül, 200 Hz-ig log-egyenes, 4 kHz-ig ±0,05 s, fölötte ±0,1 s", () => {
    const at = (f: number) => studioLimits(f, 0.25);
    expect(at(63)).toEqual({ lo: null, hi: 0.55 });
    const mid = at(Math.sqrt(63 * 200))!;
    expect(mid.hi).toBeCloseTo(0.25 + 0.175, 9);
    expect(mid.lo).toBeCloseTo(0.2, 9);
    expect(at(80)!.lo).toBeNull();
    for (const f of [200, 1000, 4000]) expect(at(f)).toEqual({ lo: 0.2, hi: 0.3 });
    expect(at(8000)!.hi).toBeCloseTo(0.35, 9);
    expect(at(8000)!.lo).toBeCloseTo(0.15, 9);
    expect([at(50), at(10000)]).toEqual([null, null]);
    // A rajzolt él ugyanaz, mint az ítélet határa
    const { upper, lower } = referenceBand(0.25);
    expect(upper[0]).toEqual([63, 0.55]);
    expect(upper[1]).toEqual([200, 0.3]);
    expect(lower.at(-1)![1]).toBeCloseTo(0.15, 9);
    expect(referenceBand(null)).toEqual({ upper: [[200, 0.5], [4000, 0.5]], lower: [[200, 0.2], [4000, 0.2]] });
  });

  it("otthoni ítélet a határértékeken", () => {
    expect([0.19, 0.2, 0.4, 0.41, 0.5, 0.51].map(homeVerdict)).toEqual(["dry", "pleasant", "pleasant", "lively", "lively", "echo"]);
  });

  it("átlag csak a 200 Hz – 4 kHz-es sávokból; T30 híján T20", () => {
    const a = decayAdvice(result([1.5, 0.9, 0.3, 0.32, 0.34, 0.36, 0.38, 0.1]));
    expect(a.avg).toBe(0.34);
    expect(bandDecay({ t30: decay(null), t20: decay(0.4) })).toBe(0.4);
    expect(bandDecay({ t30: decay(null), t20: decay(null) })).toBeNull();
  });

  it("zajos mérés: ha a sávok harmadánál több nem mérhető, nincs átlag és nincs ítélet", () => {
    expect(decayAdvice(result([1, 1, null, 0.3, 0.3, 0.3, 0.3, 0.3])).avg).toBe(0.3);
    const noisy = decayAdvice(result([1, 1, null, null, 0.3, 0.3, 0.3, 0.3]));
    expect(noisy.avg).toBeNull();
    expect(studioCheck(noisy, 0.25).avg).toBeNull();
  });

  it("feltűnő ugrás: a legnagyobb eltérés hosszabb sávja; kis eltérés nem az", () => {
    expect(decayAdvice(result([0.5, 0.9, 0.4, 0.35, 0.35, 0.35, 0.33, 0.3])).jumpAt).toBe(125);
    expect(decayAdvice(result([0.4, 0.4, 0.36, 0.35, 0.33, 0.33, 0.31, 0.3])).jumpAt).toBeNull();
    // A legnagyobb ugrás 125 és 250 Hz közt van, de a leghosszabb a 63 Hz-es sáv: azt nevezzük meg
    expect(decayAdvice(result([1, 0.8, 0.4, 0.35, 0.35, 0.35, 0.35, 0.35])).jumpAt).toBe(63);
    // 0,05 s-nál nagyobb, de a hosszabb negyedénél kisebb
    expect(decayAdvice(result([0.8, 0.7, 0.6, 0.55, 0.5, 0.5, 0.5, 0.5])).jumpAt).toBeNull();
    // Hiányzó sávon át nem hasonlítunk
    expect(decayAdvice(result([1.5, null, 0.3, 0.3, 0.3, 0.3, 0.3, 0.3])).jumpAt).toBeNull();
  });

  it("stúdió: a tűrés széle még belül van, a kilógó sávok név szerint", () => {
    const a = decayAdvice(result([0.55, 0.45, 0.3, 0.3, 0.3, 0.3, 0.3, 0.36]));
    expect(studioCheck(a, 0.25)).toEqual({ avg: "within", outside: [[125, 125], [8000, 8000]] });
    expect(studioCheck(decayAdvice(result(FC.map(() => 0.31))), 0.25).avg).toBe("longer");
    expect(studioCheck(decayAdvice(result(FC.map(() => 0.19))), 0.25).avg).toBe("shorter");
    // Kis szobánál sem fogadja el azt, amit az otthoni nézet „Nagyon száraz”-nak mond
    expect(studioCheck(decayAdvice(result(FC.map(() => 0.19))), 0.2).avg).toBe("shorter");
    expect(studioCheck(decayAdvice(result(FC.map(() => 0.2))), 0.2).avg).toBe("within");
  });
});

describe("a mély zengés hallhatósága", () => {
  it("a közölt végpontok pontosan, közte log-egyenes, a sávon kívül nincs adat", () => {
    expect(decayThreshold(63)).toEqual({ seconds: 0.51, basis: "music" });
    expect(decayThreshold(250)!.seconds).toBeCloseTo(0.12, 9);
    expect(decayThreshold(Math.sqrt(63 * 250))!.seconds).toBeCloseTo((0.51 + 0.12) / 2, 9);
    expect(decayThreshold(32)).toEqual({ seconds: 0.9, basis: "artificial" });
    expect(decayThreshold(62.9)!.basis).toBe("artificial");
    expect([decayThreshold(31), decayThreshold(251), decayThreshold(NaN)]).toEqual([null, null, null]);
    let prev = Infinity;
    for (let f = 32; f <= 250; f += 1) {
      const s = decayThreshold(f)!.seconds;
      expect(s).toBeLessThan(prev);
      prev = s;
    }
  });

  it("ítélet: a küszöb fölött hallható; mérhetetlen lecsengésre nincs ítélet", () => {
    expect(decayAudibility(63, 0.52)!.audible).toBe(true);
    expect(decayAudibility(63, 0.51)!.audible).toBe(false);
    expect(decayAudibility(38, 1.2)).toMatchObject({ audible: true, basis: "artificial" });
    for (const v of [null, undefined, NaN, 0]) expect(decayAudibility(63, v)).toBeNull();
    expect(decayAudibility(20, 2)).toBeNull();
  });
});

describe("ajánlott lecsengés: a kártya", () => {
  let host: HTMLDivElement;
  let root: Root;
  beforeAll(() => loadI18nAndRo());
  beforeEach(() => {
    localStorage.clear();
    useAppStore.setState({ lang: "hu" });
    useMeasureStore.setState({ decayRef: "home", roomVolume: null });
    useRoomPlanStore.setState({ room: DEFAULT_ROOM_PLAN.room });
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
  });
  afterEach(() => {
    act(() => root.unmount());
    host.remove();
  });
  const show = (s: Array<number | null>) => act(() => root.render(<DecayAdviceCard result={result(s)} colorIndex={0} t={t} />));
  const verdict = () => q("decay-verdict")!.textContent!;
  const type = (value: string) =>
    act(() => {
      const el = q("decay-volume") as HTMLInputElement;
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, value);
      el.dispatchEvent(new Event("input", { bubbles: true }));
    });

  it("otthon: egy mondat, az átlag és az ugrás; térfogatot nem kér", () => {
    show([1.2, 0.9, 0.36, 0.34, 0.33, 0.33, 0.34, 0.3]);
    expect(verdict()).toContain("Kellemes: a stúdiókra ajánlott tartományban van.");
    expect(verdict()).toContain("Átlag 200 Hz és 4 kHz között: 0,34 s.");
    expect(verdict()).toContain("A(z) 63 Hz körül sokkal hosszabb");
    expect(q("decay-volume")).toBeNull();
    show(FC.map(() => 0.7));
    expect(verdict()).toContain("Visszhangos.");
  });

  it("nem mérhető lecsengés: ezt mondja, ítélet nélkül", () => {
    show(FC.map((_, i) => (i < 5 ? null : 0.3)));
    expect(verdict()).toContain("nem számolható átlag");
    expect(verdict()).not.toContain("Kellemes");
  });

  it("stúdió térfogat nélkül: az alapméretű rajz nem számít, a térfogat beírható és megmarad", () => {
    show(FC.map(() => 0.3));
    click(q("decay-ref-studio"));
    expect(q("decay-volume-plan")).toBeNull();
    expect(q("decay-advice")!.textContent).toContain("még nincs beállítva a szobád mérete");
    expect(verdict()).toContain("Kellemes");
    type("5");
    expect(q("decay-volume-error")!.textContent).toBe("10 és 1000 m³ közötti érték adható meg.");
    expect(useMeasureStore.getState().roomVolume).toBeNull();
    type("100");
    expect(q("decay-volume-error")).toBeNull();
    expect(verdict()).toContain("Az átlag a stúdióajánláson belül van.");
    expect(verdict()).toContain("Ekkora szobára az ajánlás 0,25 s, ±0,05 s tűréssel.");
    expect(verdict()).not.toContain("legrövidebb");
    expect(readMeasurePrefs()).toMatchObject({ decayRef: "studio", roomVolume: 100 });
    type("30");
    expect(verdict()).toContain("Ekkora szobára az ajánlás 0,20 s");
    expect(verdict()).toContain("Kis szobánál a legrövidebb ajánlott idő 0,2 s.");
  });

  it("beállított szobarajznál a térfogat onnan jön, és a beírtat megelőzi", () => {
    expect(planVolume(DEFAULT_ROOM_PLAN.room)).toBeNull();
    useMeasureStore.setState({ decayRef: "studio", roomVolume: 100 });
    show(FC.map(() => 0.3));
    act(() => useRoomPlanStore.setState({ room: { width: 4.5, depth: 5, height: 2.4 } }));
    expect(q("decay-volume-plan")!.textContent).toBe("A szoba térfogata a szobarajzból: 54 m³.");
    expect(q("decay-volume")).toBeNull();
    expect(verdict()).toContain("Az átlag hosszabb a stúdióajánlásnál.");
    expect(verdict()).toContain("Az ajánlott sávon kívül: 250 Hz – 4 kHz.");
  });
});
