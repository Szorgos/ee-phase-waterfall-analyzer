import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { PresetEntry, PresetsDoc } from "@/dsp/presets";
import type { EqBandPayload } from "@/ws/protocol";

// A valódi store fut; csak a WS-küldés helyett gyűjtjük az üzeneteket
const sent: Array<{ type: string; [k: string]: unknown }> = [];

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: { type: string }) => {
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  subscribeSpectrum: () => () => {},
  subscribeEqResponse: () => () => {},
  getLastSpectrum: () => null,
  getLastEqResponse: () => null,
}));

import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";

const band = (freq: number, gain = 0): EqBandPayload => ({ type: 1, mode: 0, slope: 0, freq, gain, q: 1, width: 4 });

const splitEntry = (kind: string, extra: Partial<PresetEntry> = {}): PresetEntry => ({
  kind,
  bands: [band(100, 2)],
  bandsR: [band(200, -1)],
  eqSplit: true,
  preamp: -2,
  eqMode: 0,
  ...extra,
});

const commonEntry = (kind: string, extra: Partial<PresetEntry> = {}): PresetEntry => ({
  kind,
  bands: [band(100, 2)],
  preamp: -2,
  eqMode: 0,
  ...extra,
});

/** Profil betöltése a store saját útján, majd a betöltés üzeneteinek eldobása */
function load(entry: PresetEntry): void {
  const doc: PresetsDoc = { version: 1, active: null, presets: { P: entry } };
  useDspStore.setState({ presetsDoc: doc, editZone: 0 });
  useDspStore.getState().selectPreset("P");
  vi.advanceTimersByTime(2000);
  sent.length = 0;
}

/** A motorba mentett profildokumentumok (save_presets), időrendben */
const saves = (): PresetsDoc[] =>
  sent.filter((m) => m.type === "save_presets").map((m) => JSON.parse(m.data as string) as PresetsDoc);

const lastSave = (): PresetsDoc => {
  const all = saves();
  expect(all.length).toBeGreaterThan(0);
  return all[all.length - 1]!;
};

/** A jobb (vagy bal) csatorna egyetlen sávjának módosítása, ahogy a felület teszi */
function edit(channel: "L" | "R", patch: Partial<EqBandPayload>): void {
  useDspStore.getState().setEqActiveChannel(channel);
  useDspStore.getState().updateActiveBands((prev) => prev.map((b) => ({ ...b, ...patch })));
  vi.advanceTimersByTime(1000);
}

beforeAll(() => {
  window.AQ_I18N = {
    hu: { "preset.modifiedSuffix": " – egyedi" },
    en: { "preset.modifiedSuffix": " – custom" },
  };
});

beforeEach(() => {
  vi.useFakeTimers();
  localStorage.clear();
  sent.length = 0;
  useAppStore.setState({ lang: "hu" });
});

afterEach(() => {
  vi.runOnlyPendingTimers();
  vi.useRealTimers();
});

describe("profil automatikus mentése – külön bal/jobb", () => {
  it.each<[string, Partial<EqBandPayload>]>([
    ["erősítés", { gain: -6 }],
    ["frekvencia", { freq: 3000 }],
    ["jóság", { q: 4 }],
    ["típus", { type: 3 }],
    ["szűrőmód", { mode: 6 }],
    ["meredekség", { slope: 2 }],
    ["szélesség", { width: 2 }],
  ])("csak a jobb csatornán módosított %s a profilba kerül", (_name, patch) => {
    load(splitEntry("manual"));
    edit("R", patch);
    const p = lastSave().presets.P!;
    expect(p.bandsR).toEqual([{ ...band(200, -1), ...patch }]);
    expect(p.bands).toEqual([band(100, 2)]);
    expect(p.eqSplit).toBe(true);
  });

  it("a jobb csatornán hozzáadott és törölt sáv is mentődik", () => {
    load(splitEntry("manual"));
    useDspStore.getState().setEqActiveChannel("R");
    useDspStore.getState().addEqBand(5000, 3);
    vi.advanceTimersByTime(1000);
    expect(lastSave().presets.P!.bandsR!.map((b) => b.freq)).toEqual([200, 5000]);
    expect(lastSave().presets.P!.bands).toEqual([band(100, 2)]);

    useDspStore.getState().deleteSelectedBand();
    vi.advanceTimersByTime(1000);
    expect(lastSave().presets.P!.bandsR).toEqual([band(200, -1)]);
  });

  it("importált profilnál a jobb oldali módosítás új, saját profilba kerül, az eredeti nem változik", () => {
    load(splitEntry("autoeq"));
    edit("R", { gain: -6 });
    const doc = lastSave();
    expect(doc.active).toBe("P – egyedi");
    expect(doc.presets.P).toEqual(splitEntry("autoeq"));
    expect(doc.presets["P – egyedi"]!.kind).toBe("manual");
    expect(doc.presets["P – egyedi"]!.bandsR).toEqual([band(200, -6)]);
  });

  it("az új profil utótagja a felület nyelvén készül", () => {
    useAppStore.setState({ lang: "en" });
    load(splitEntry("autoeq"));
    edit("R", { gain: -6 });
    expect(lastSave().active).toBe("P – custom");
  });

  it("importált profilnál a külön B/J kikapcsolása nem törli az eredeti jobb sávjait", () => {
    load(splitEntry("import"));
    useDspStore.getState().setEqSplit(false);
    vi.advanceTimersByTime(1000);
    const doc = lastSave();
    expect(doc.presets.P).toEqual(splitEntry("import"));
    expect(doc.presets["P – egyedi"]!.bandsR).toBeUndefined();
    expect(doc.presets["P – egyedi"]!.eqSplit).toBeUndefined();
  });

  it("importált profilnál a külön B/J bekapcsolása magában nem hoz létre új profilt", () => {
    load(commonEntry("autoeq"));
    useDspStore.getState().setEqSplit(true);
    vi.advanceTimersByTime(1000);
    const doc = lastSave();
    expect(Object.keys(doc.presets)).toEqual(["P"]);
    expect(doc.presets.P!.eqSplit).toBe(true);
    expect(doc.presets.P!.bandsR).toEqual([band(100, 2)]);
  });

  it("külön B/J-ben változás nélkül nincs mentés", () => {
    load(splitEntry("manual"));
    edit("R", {});
    edit("L", {});
    expect(saves()).toHaveLength(0);
  });

  it("bal/jobb nélkül a megmaradt jobb oldali sávok nem okoznak mentést", () => {
    load(commonEntry("autoeq"));
    // pl. a motor állapotából a store-ban maradt, de nem használt jobb sávok
    useDspStore.setState({ bandsR: [band(9000, 9)] });
    useDspStore.getState().updateActiveBands((prev) => prev.map((b) => ({ ...b })));
    vi.advanceTimersByTime(1000);
    expect(saves()).toHaveLength(0);
  });
});

describe("profil automatikus mentése – EQ-mód és késleltetés", () => {
  it("az EQ-mód helyben mentődik, importált profilnál is új profil nélkül", () => {
    load(splitEntry("autoeq"));
    useDspStore.getState().setEqMode(1);
    const doc = lastSave();
    expect(Object.keys(doc.presets)).toEqual(["P"]);
    expect(doc.presets.P!.eqMode).toBe(1);
    expect(doc.presets.P!.bandsR).toEqual([band(200, -1)]);
  });

  it("változatlan EQ-módnál nincs mentés", () => {
    load(splitEntry("manual"));
    useDspStore.getState().setEqMode(0);
    expect(saves()).toHaveLength(0);
  });

  it("a csak a jobb csatornán módosított késleltetés a késleltetést tároló profilba kerül, egyetlen mentéssel", () => {
    load(splitEntry("manual", { delayLMs: 1, delayRMs: 0.5 }));
    for (const delayR of [0.6, 0.8, 1.2]) useDspStore.getState().setOutstage({ delayR });
    vi.advanceTimersByTime(1000);
    expect(saves()).toHaveLength(1);
    expect(lastSave().presets.P!.delayLMs).toBe(1);
    expect(lastSave().presets.P!.delayRMs).toBe(1.2);
  });

  it("a nullára állított késleltetés is mentődik", () => {
    load(commonEntry("manual", { delayLMs: 1, delayRMs: 0 }));
    useDspStore.getState().setOutstage({ delayL: 0 });
    vi.advanceTimersByTime(1000);
    expect(lastSave().presets.P!.delayLMs).toBe(0);
  });

  it("késleltetést nem tároló profilhoz a késleltetés módosítása magában nem ír", () => {
    load(splitEntry("manual"));
    useDspStore.getState().setModuleEnabled("outstage", true);
    useDspStore.getState().setOutstage({ delayR: 2 });
    vi.advanceTimersByTime(1000);
    expect(saves()).toHaveLength(0);
  });

  it("a késleltetésen kívüli kimeneti beállítás nem ír a profilba", () => {
    load(splitEntry("manual", { delayLMs: 1, delayRMs: 0.5 }));
    useDspStore.getState().setOutstage({ gainR: -3 });
    vi.advanceTimersByTime(1000);
    expect(saves()).toHaveLength(0);
  });

  it.each(["manual", "autoeq"])("zónaszerkesztéskor a zóna sávjai nem írják a fő kimenet %s profilját", (kind) => {
    load(splitEntry(kind));
    useDspStore.getState().setEditZone(1);
    // a motor a zóna láncát küldi vissza
    useDspStore.setState({ bands: [band(5000, 4)], bandsR: [], eqSplit: false });
    edit("L", { gain: 7 });
    useDspStore.getState().addEqBand(8000, 2);
    useDspStore.getState().setEqSplit(true);
    vi.advanceTimersByTime(1000);
    expect(saves()).toHaveLength(0);
    expect(useDspStore.getState().presetsDoc.presets.P).toEqual(splitEntry(kind));
  });

  it("a zónára váltás előtt a fő kimenet még el nem mentett módosítása mentődik", () => {
    load(splitEntry("manual"));
    useDspStore.getState().updateActiveBands((prev) => prev.map((b) => ({ ...b, gain: -6 })));
    vi.advanceTimersByTime(100);
    useDspStore.getState().setEditZone(1);
    expect(lastSave().presets.P!.bands).toEqual([band(100, -6)]);
    useDspStore.setState({ bands: [band(5000, 4)] });
    vi.advanceTimersByTime(2000);
    expect(saves()).toHaveLength(1);
  });

  it("zónaszerkesztéskor az EQ-mód és a késleltetés nem íródik a fő kimenet profiljába", () => {
    load(splitEntry("manual", { delayLMs: 1, delayRMs: 0.5 }));
    useDspStore.setState({ editZone: 1 });
    useDspStore.getState().setEqMode(2);
    useDspStore.getState().setOutstage({ delayR: 3 });
    vi.advanceTimersByTime(1000);
    expect(saves()).toHaveLength(0);
  });
});
