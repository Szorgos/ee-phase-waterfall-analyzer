import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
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

import { applyImportedConfig } from "@/dsp/importApply";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";

const band = (gain: number): EqBandPayload => ({ type: 1, mode: 0, slope: 0, freq: 100, gain, q: 1, width: 4 });
const entry = (gain: number, extra: Partial<PresetEntry> = {}): PresetEntry => ({
  kind: "manual",
  bands: [band(gain)],
  preamp: -12,
  eqMode: 0,
  ...extra,
});

const dsp = () => useDspStore.getState();
const doc = () => dsp().presetsDoc;
const saves = (): PresetsDoc[] =>
  sent.filter((m) => m.type === "save_presets").map((m) => JSON.parse(m.data as string) as PresetsDoc);
const gainOf = (d: PresetsDoc, name: string) => d.presets[name]!.bands[0]!.gain;
const setGain = (gain: number) => dsp().updateActiveBands((prev) => prev.map((b) => ({ ...b, gain })));

/** Az A profil betöltve, függő mentés nincs */
function start(presets: Record<string, PresetEntry>): void {
  useDspStore.setState({ presetsDoc: { version: 1, active: null, presets }, editZone: 0, hasEngineState: true });
  dsp().selectPreset("A");
  vi.advanceTimersByTime(2000);
  sent.length = 0;
}

beforeEach(() => {
  vi.useFakeTimers();
  localStorage.clear();
  // A névvégződés lefordított szöveg (preset.modifiedSuffix)
  window.AQ_I18N = { hu: { "preset.modifiedSuffix": " – egyedi" } };
  useAppStore.setState({ lang: "hu" });
  useDspStore.setState((s) => ({
    modules: { ...s.modules, outstage: false },
    outstage: { ...s.outstage, delayL: 0, delayR: 0 },
  }));
  sent.length = 0;
});

afterEach(() => {
  vi.runOnlyPendingTimers();
  vi.useRealTimers();
});

describe("gyors profilváltás: a függő állítás a régi profilba kerül", () => {
  it("mindkét irányban, egyetlen mentéssel, a választott profil az aktív", () => {
    start({ A: entry(2), B: entry(5) });
    setGain(-6);
    vi.advanceTimersByTime(100);
    dsp().selectPreset("B");
    expect(saves()).toHaveLength(1);
    expect(saves()[0]!.active).toBe("B");
    expect(gainOf(saves()[0]!, "A")).toBe(-6);
    expect(gainOf(saves()[0]!, "B")).toBe(5);

    setGain(-3);
    vi.advanceTimersByTime(100);
    dsp().selectPreset("A");
    expect(saves()).toHaveLength(2);
    expect(saves()[1]!.active).toBe("A");
    expect(gainOf(saves()[1]!, "A")).toBe(-6);
    expect(gainOf(saves()[1]!, "B")).toBe(-3);
    // A visszaváltáskor a mentett állítás szól
    expect(dsp().bands[0]!.gain).toBe(-6);

    vi.advanceTimersByTime(3000);
    expect(saves()).toHaveLength(2);
  });

  it("a preamp függő módosítása is mentődik", () => {
    start({ A: entry(2), B: entry(5) });
    dsp().setPreamp(-15);
    dsp().selectPreset("B");
    expect(saves().at(-1)!.presets.A!.preamp).toBe(-15);
    expect(saves().at(-1)!.presets.B!.preamp).toBe(-12);
  });

  it.each(["import", "autoeq"])("%s profilnál új, „– egyedi” profil készül, de soha nem lesz aktív", (kind) => {
    start({ A: entry(2, { kind }), B: entry(5) });
    setGain(-6);
    dsp().selectPreset("B");
    vi.advanceTimersByTime(3000);
    expect(saves().map((d) => d.active)).toEqual(["B"]);
    const d = saves()[0]!;
    expect(d.presets.A).toEqual(entry(2, { kind }));
    expect(gainOf(d, "A – egyedi")).toBe(-6);
    expect(d.presets["A – egyedi"]!.kind).toBe("manual");
    expect(doc().active).toBe("B");
    expect(dsp().bands[0]!.gain).toBe(5);
  });

  it("a késleltetés függő módosítása is a régi profilba kerül, a sávval együtt is egy mentéssel", () => {
    start({ A: entry(2, { delayLMs: 1, delayRMs: 0 }), B: entry(5, { delayLMs: 4, delayRMs: 0 }) });
    dsp().setOutstage({ delayL: 3 });
    dsp().selectPreset("B");
    expect(saves()).toHaveLength(1);
    expect(saves()[0]!.presets.A!.delayLMs).toBe(3);
    expect(saves()[0]!.presets.B!.delayLMs).toBe(4);

    dsp().setOutstage({ delayL: 6 });
    setGain(-3);
    dsp().selectPreset("A");
    expect(saves()).toHaveLength(2);
    expect(saves()[1]!.presets.B!.delayLMs).toBe(6);
    expect(gainOf(saves()[1]!, "B")).toBe(-3);
    expect(saves()[1]!.presets.A!.delayLMs).toBe(3);
    vi.advanceTimersByTime(3000);
    expect(saves()).toHaveLength(2);
  });

  it("függő módosítás nélkül csak a váltás megy ki, a profilok nem változnak", () => {
    const presets = { A: entry(2, { delayLMs: 1, delayRMs: 0 }), B: entry(5) };
    start(presets);
    dsp().selectPreset("B");
    vi.advanceTimersByTime(3000);
    expect(saves()).toHaveLength(1);
    expect(saves()[0]).toEqual({ version: 1, active: "B", presets });
  });

  it("ugyanannak a profilnak az újratöltése eldobja az állítást", () => {
    start({ A: entry(2, { kind: "import" }), B: entry(5) });
    setGain(-6);
    dsp().selectPreset("A");
    vi.advanceTimersByTime(3000);
    expect(Object.keys(doc().presets)).toEqual(["A", "B"]);
    expect(gainOf(doc(), "A")).toBe(2);
    expect(dsp().bands[0]!.gain).toBe(2);
  });
});

describe("más műveletek függő mentéssel", () => {
  it("törlésnél az állítás eldobódik, a törölt profil nem jön vissza", () => {
    start({ A: entry(2), B: entry(5) });
    setGain(-6);
    dsp().deleteActivePreset();
    dsp().selectPreset("B");
    vi.advanceTimersByTime(3000);
    expect(Object.keys(doc().presets)).toEqual(["B"]);
    expect(gainOf(doc(), "B")).toBe(5);
  });

  it("átnevezés után az állítás az új néven mentődik", () => {
    start({ A: entry(2), B: entry(5) });
    setGain(-6);
    dsp().renameActivePreset("C");
    dsp().selectPreset("B");
    vi.advanceTimersByTime(3000);
    expect(Object.keys(doc().presets).sort()).toEqual(["B", "C"]);
    expect(gainOf(doc(), "C")).toBe(-6);
    expect(doc().active).toBe("B");
  });

  it("importnál az állítás a régi profilba kerül, az importált lesz az aktív", async () => {
    start({ A: entry(2), B: entry(5) });
    setGain(-6);
    await applyImportedConfig(
      { bandsL: [band(3)], bandsR: [], eqSplit: false, preamp: -8, delayLMs: 0, delayRMs: 0 } as never,
      { presetName: "Uj", kind: "import", resetOtherModules: false } as never
    );
    vi.advanceTimersByTime(3000);
    expect(doc().active).toBe("Uj");
    expect(gainOf(doc(), "A")).toBe(-6);
    expect(gainOf(doc(), "Uj")).toBe(3);
  });

  it("IR profilként mentésénél az állítás a régi profilba kerül, az IR-profil lesz az aktív", () => {
    start({ A: entry(2), B: entry(5) });
    setGain(-6);
    dsp().uploadIr({ name: "terem.wav", sr: 48000, channels: [new Float32Array([1, 0])], frames: 2 }, true);
    vi.advanceTimersByTime(3000);
    expect(doc().active).toBe("terem");
    expect(gainOf(doc(), "A")).toBe(-6);
  });

  it("zónára váltás előtt a fő kimenet késleltetése is mentődik", () => {
    start({ A: entry(2, { delayLMs: 1, delayRMs: 0 }), B: entry(5) });
    dsp().setOutstage({ delayL: 3 });
    dsp().setEditZone(1);
    expect(saves().at(-1)!.presets.A!.delayLMs).toBe(3);
  });

  it("a zóna késleltetése visszaváltás után sem kerül a fő kimenet profiljába", () => {
    start({ A: entry(2, { delayLMs: 1, delayRMs: 0 }), B: entry(5) });
    dsp().setEditZone(1);
    dsp().setOutstage({ delayL: 9 });
    dsp().setEditZone(0);
    dsp().selectPreset("B");
    vi.advanceTimersByTime(3000);
    expect(doc().presets.A!.delayLMs).toBe(1);
  });
});

describe("a motor vált profilt (automatikus profil, másik kliens)", () => {
  const presets = () => ({ A: entry(2), B: entry(5), C: entry(1) });
  const engineState = (reason: string, d: PresetsDoc, gain: number) =>
    dsp().ingestServerMessage({ type: "state", reason, bands: [band(gain)], preamp: -12, eqSplit: false, presets: d } as never);

  it("az állítás a régi profilba kerül, a motor választása és a többi friss profil marad", () => {
    start(presets());
    setGain(-6);
    engineState("sync", { version: 1, active: "B", presets: { ...presets(), C: entry(7) } }, 5);
    vi.advanceTimersByTime(3000);
    expect(saves()).toHaveLength(1);
    const d = saves()[0]!;
    expect(d.active).toBe("B");
    expect([gainOf(d, "A"), gainOf(d, "B"), gainOf(d, "C")]).toEqual([-6, 5, 7]);
    expect(doc().active).toBe("B");
    expect(dsp().bands[0]!.gain).toBe(5);
  });

  it("importált profilnál „– egyedi” készül, a motor profilja marad aktív", () => {
    const p = { ...presets(), A: entry(2, { kind: "autoeq" }) };
    start(p);
    setGain(-6);
    engineState("sync", { version: 1, active: "B", presets: p }, 5);
    expect(saves().map((d) => d.active)).toEqual(["B"]);
    expect(gainOf(saves()[0]!, "A")).toBe(2);
    expect(gainOf(saves()[0]!, "A – egyedi")).toBe(-6);
  });

  it.each<[string, () => void]>([
    ["függő módosítás nélkül", () => engineState("sync", { version: 1, active: "B", presets: presets() }, 5)],
    [
      "közben törölt régi profilnál",
      () => {
        setGain(-6);
        engineState("sync", { version: 1, active: "B", presets: { B: entry(5) } }, 5);
      },
    ],
    [
      "közben mással módosított régi profilnál",
      () => {
        setGain(-6);
        engineState("sync", { version: 1, active: "B", presets: { ...presets(), A: entry(4, { updated: "2026" }) } }, 5);
      },
    ],
    [
      "visszaállításkor (teljes állapot)",
      () => {
        setGain(-6);
        engineState("full", { version: 1, active: "B", presets: presets() }, 5);
      },
    ],
  ])("%s nincs mentés", (_name, act) => {
    start(presets());
    act();
    vi.advanceTimersByTime(3000);
    expect(saves()).toHaveLength(0);
    expect(doc().active).toBe("B");
  });
});
