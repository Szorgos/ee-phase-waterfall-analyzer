/**
 * Fejhallgató-korrekció: mérőfej-leképezés a tárolóban lévő valódi `autoeq_index.js` minden elemén,
 * a célgörbe-listák és a letöltési címek.
 */
import fs from "node:fs";
import path from "node:path";
import { describe, expect, it } from "vitest";
import { AUTOEQ_RAW_BASE } from "@/dsp/importApply";
import {
  AutoEqDownloadError,
  AUTOEQ_REPO_RAW,
  downloadAutoEqMeasurement,
  rawMeasurementAvailable,
  AUTOEQ_TARGET_NAMES,
  autoEqMeasurementUrl,
  autoEqTargetUrl,
  classifyIndexItem,
  FLAT_TARGET_ID,
  targetsForRig,
  type FormFactor,
  type IndexItemLike,
  type MeasurementRig,
} from "@/dsp/rigMap";
function loadRealIndex(): IndexItemLike[] {
  const file = path.resolve(process.cwd(), "../autoeq_index.js");
  const txt = fs.readFileSync(file, "utf8");
  return JSON.parse(txt.slice(txt.indexOf("["), txt.lastIndexOf("]") + 1)) as IndexItemLike[];
}

describe("mérőfej-leképezés (valódi autoeq_index.js)", () => {
  const index = loadRealIndex();
  const RIGS: MeasurementRig[] = ["5128", "gras", "711", "hms", "innerfidelity", "headphonecom", "unknown"];
  const FORMS: FormFactor[] = ["over-ear", "in-ear", "earbud", "unknown"];

  it("minden elemnek van mérőfeje vagy „ismeretlen” címkéje, és formája", () => {
    expect(index.length).toBeGreaterThan(5000);
    const counts = new Map<MeasurementRig, number>();
    for (const it of index) {
      const info = classifyIndexItem(it);
      expect(RIGS).toContain(info.rig);
      expect(FORMS).toContain(info.form);
      expect(info.form, it.path).not.toBe("unknown");
      counts.set(info.rig, (counts.get(info.rig) ?? 0) + 1);
    }
    // Minden ismert mérőfej előfordul a valódi indexben
    for (const r of RIGS) expect(counts.get(r) ?? 0, r).toBeGreaterThan(0);
  });

  it("az ismert források besorolása", () => {
    const expectRig = (pred: (it: IndexItemLike) => boolean, rig: MeasurementRig): void => {
      const items = index.filter(pred);
      expect(items.length).toBeGreaterThan(0);
      for (const it of items) expect(classifyIndexItem(it).rig, `${it.source} ${it.path}`).toBe(rig);
    };
    expectRig((it) => it.source === "crinacle on 711", "711");
    expectRig((it) => it.source === "crinacle on Bruel & Kjaer 4620", "711");
    expectRig((it) => it.source === "crinacle on GRAS 43AG-7", "gras");
    expectRig((it) => it.source === "crinacle on EARS + 711", "unknown");
    expectRig((it) => /on Bruel & Kjaer 5128$/.test(it.source), "5128");
    expectRig((it) => it.source === "Rtings on HMS II.3", "hms");
    expectRig((it) => it.source === "HypetheSonics on GRAS RA0045", "gras");
    expectRig((it) => it.source === "oratory1990", "gras");
    expectRig((it) => it.source === "Innerfidelity", "innerfidelity");
    expectRig((it) => it.source === "Headphone.com Legacy", "headphonecom");
    expectRig((it) => it.source === "Super Review", "unknown");
    expectRig((it) => it.source === "HypetheSonics", "unknown");

    const hd = { name: "X", path: "oratory1990/over-ear/Sennheiser%20HD%20600", source: "oratory1990" };
    expect(classifyIndexItem(hd)).toEqual({ rig: "gras", form: "over-ear" });
    expect(classifyIndexItem({ name: "Y", path: "crinacle/711%20in-ear/Y", source: "crinacle on 711" })).toEqual({
      rig: "711",
      form: "in-ear",
    });
  });

  it("mérőfejenként választható célgörbék: csak létező nevek, a lapos mindig benne", () => {
    const names = new Set<string>(AUTOEQ_TARGET_NAMES);
    for (const r of RIGS) {
      for (const f of FORMS) {
        const list = targetsForRig(r, f);
        expect(list.length).toBeGreaterThan(1);
        expect(list[list.length - 1]).toBe(FLAT_TARGET_ID);
        expect(new Set(list).size).toBe(list.length);
        for (const n of list.slice(0, -1)) expect(names.has(n), `${r}/${f}: ${n}`).toBe(true);
      }
    }
    expect(targetsForRig("hms", "over-ear")[0]).toBe("HMS II.3 Harman over-ear 2018 without bass");
    expect(targetsForRig("5128", "in-ear")[0]).toBe("Diffuse field 5128");
    expect(targetsForRig("gras", "earbud")).toEqual(targetsForRig("gras", "in-ear"));
  });

  it("nyers mérés elérhetősége: a crinacle-elemeknél nincs, a többinél van", async () => {
    const crin = index.filter((it) => it.path.startsWith("crinacle/"));
    expect(crin.length).toBeGreaterThan(1000);
    for (const it of crin) expect(rawMeasurementAvailable(it)).toBe(false);
    const others = index.filter((it) => !it.path.startsWith("crinacle/"));
    for (const it of others) expect(rawMeasurementAvailable(it), it.path).toBe(true);
    // Ilyen elemnél a letöltés hálózati kérés nélkül, egyértelmű kóddal hiúsul meg
    const err = await downloadAutoEqMeasurement(crin[0]!).catch((e: unknown) => e);
    expect(err).toBeInstanceOf(AutoEqDownloadError);
    expect((err as AutoEqDownloadError).code).toBe("no_raw_measurement");
  });

  it("letöltési címek", () => {
    expect(`${AUTOEQ_REPO_RAW}/results`).toBe(AUTOEQ_RAW_BASE);
    expect(autoEqTargetUrl("Harman over-ear 2018")).toBe(
      "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/targets/Harman%20over-ear%202018.csv"
    );
    expect(autoEqTargetUrl("Diffuse field 5128 -1dB per octave")).toBe(
      "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/targets/Diffuse%20field%205128%20-1dB%20per%20octave.csv"
    );
    expect(
      autoEqMeasurementUrl({ name: "Sennheiser HD 600", path: "oratory1990/over-ear/Sennheiser%20HD%20600", source: "oratory1990" })
    ).toBe(
      "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/oratory1990/over-ear/Sennheiser%20HD%20600/Sennheiser%20HD%20600.csv"
    );
  });
});
