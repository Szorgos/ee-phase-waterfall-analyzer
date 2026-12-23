/**
 * K21: a mély sávok választható kezelése FIR és FFT EQ-módban („Pontos” / „Végig lineáris”). A valódi EQ-fejléc és a
 * valódi tárolók futnak, csak a WS-küldés van kiváltva.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisBassJointResult, BassJointModel, ClientMessage, EqBandPayload } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sent: ClientMessage[] = [];
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
  switchToClassicUi: () => {},
  subscribeSpectrum: () => () => {},
  subscribeEqResponse: () => () => {},
  getLastSpectrum: () => null,
  getLastEqResponse: () => null,
}));

import { appliedState, planBassJointApply, type EqState } from "@/dsp/bassJoint";
import { compileBands, computeAutoPreamp, evalCompiledAt, linearKernelGainDb } from "@/dsp/eqMath";
import { sanitizePresetsDoc, type PresetEntry } from "@/dsp/presets";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { bassBandsMinPhase, linearKernelOf, useDspStore } from "@/store/dspStore";
import { decrampFactor } from "@/utils/upsampleStatus";
import { EqHeaderControls } from "@/views/sound/EqHeaderControls";
import { choose, loadI18nAndRo, q } from "./measureHarness";

const INITIAL = useDspStore.getState();
const band = (freq: number, gain: number, qv = 1): EqBandPayload => ({ type: 1, mode: 0, slope: 0, freq, gain, q: qv, width: 4 });

let host: HTMLDivElement;
let root: Root;

const render = () => act(() => root.render(<EqHeaderControls />));
const modes = () => sent.filter((m) => m.type === "set_eq_mode") as Extract<ClientMessage, { type: "set_eq_mode" }>[];
/** A motor állapotüzenete, ahogy a híd küldi (`eqLowBands` nélkül: régebbi motor). */
const engineState = (extra: Record<string, unknown>) =>
  act(() => useDspStore.getState().ingestServerMessage({ type: "state", reason: "sync", ...extra } as never));

const loadProfile = (entry: PresetEntry) => {
  useDspStore.setState({ presetsDoc: { version: 1, active: null, presets: { P: entry } }, editZone: 0 });
  act(() => useDspStore.getState().selectPreset("P"));
};
const savedP = () => {
  const saves = sent.filter((m) => m.type === "save_presets") as { data: string }[];
  return saves.length ? (JSON.parse(saves[saves.length - 1]!.data).presets.P as PresetEntry) : null;
};

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  vi.useFakeTimers();
  useDspStore.setState(
    { ...INITIAL, hasEngineState: true, modules: { ...INITIAL.modules, eq: true }, bands: [band(1000, 0)] },
    true
  );
  useAppStore.setState({ connectionPhase: "connected", lang: "hu", sampleRate: 48000 });
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  sent.length = 0;
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
  vi.runOnlyPendingTimers();
  vi.useRealTimers();
});

describe("K21: a választó", () => {
  it("csak FIR és FFT módban látszik, a motor állását mutatja, és régebbi motornál nem jelenik meg", () => {
    render();
    for (const [eqMode, visible] of [[0, false], [1, true], [2, true], [3, false]] as const) {
      engineState({ eqMode, eqLowBands: 1 });
      expect(q("select-eq-low-bands") !== null).toBe(visible);
    }
    engineState({ eqMode: 2, eqLowBands: 1 });
    const el = q("select-eq-low-bands") as HTMLSelectElement;
    expect(el.value).toBe("1");
    expect([...el.options].map((o) => o.textContent)).toEqual(["Pontos (javasolt)", "Végig lineáris"]);
    expect([...el.options].every((o) => o.title.length > 20)).toBe(true);
    expect(el.closest(".aq-eq-menu-row")?.textContent).toContain("Mély sávok");
    engineState({ eqMode: 2, eqLowBands: 0 });
    expect(el.value).toBe("0");
    engineState({ eqMode: 2 });
    expect(q("select-eq-low-bands")).toBeNull();
  });

  it("a választás a set_eq_mode-ban megy ki a mostani móddal, és az aktív profilba íródik", () => {
    engineState({ eqMode: 2, eqLowBands: 0 });
    loadProfile({ kind: "autoeq", bands: [band(100, -2)], preamp: -2, eqMode: 2 });
    render();
    sent.length = 0;
    choose(q("select-eq-low-bands"), "1");
    expect(modes()).toEqual([{ type: "set_eq_mode", val: 2, eqLowBands: 1, seq: expect.any(Number) }]);
    expect(sent.some((m) => m.type === "get_eq_response")).toBe(true);
    expect(useDspStore.getState().eqLowBands).toBe(1);
    expect(savedP()?.eqLowBands).toBe(1);
    sent.length = 0;
    choose(q("select-eq-low-bands"), "0");
    expect(modes()[0]).toMatchObject({ val: 2, eqLowBands: 0 });
    expect(savedP()?.eqLowBands).toBe(0);
    // Az EQ-mód váltása a mély sávok beállításához nem nyúl
    act(() => useDspStore.getState().setEqLowBands(1));
    sent.length = 0;
    choose(q("select-eq-mode"), "1");
    expect(modes()[0]).toEqual({ type: "set_eq_mode", val: 1, seq: expect.any(Number) });
    expect(useDspStore.getState().eqLowBands).toBe(1);
  });

  it("a profil betöltése a beállítást is küldi; hiányzó mezőnél pontos, régebbi motornak nem megy mező", () => {
    engineState({ eqMode: 0, eqLowBands: 1 });
    loadProfile({ kind: "manual", bands: [band(100, -2)], preamp: -2, eqMode: 2 });
    expect(modes()[0]).toMatchObject({ val: 2, eqLowBands: 0 });
    expect(useDspStore.getState().eqLowBands).toBe(0);
    sent.length = 0;
    loadProfile({ kind: "manual", bands: [band(100, -2)], preamp: -2, eqMode: 1, eqLowBands: 1 });
    expect(modes()[0]).toMatchObject({ val: 1, eqLowBands: 1 });
    expect(useDspStore.getState().eqLowBands).toBe(1);

    engineState({ eqMode: 0 });
    sent.length = 0;
    loadProfile({ kind: "manual", bands: [band(100, -2)], preamp: -2, eqMode: 1, eqLowBands: 1 });
    act(() => useDspStore.getState().setEqMode(2, 1));
    expect(modes().length).toBe(2);
    expect(modes().every((m) => !("eqLowBands" in m))).toBe(true);
    expect(useDspStore.getState().eqLowBands).toBeNull();
  });

  it("a profildokumentum beolvasása megtartja a mezőt", () => {
    const doc = sanitizePresetsDoc({
      version: 1,
      active: "A",
      presets: { A: { kind: "manual", bands: [], preamp: 0, eqMode: 2, eqLowBands: 1 }, B: { kind: "manual", bands: [], preamp: 0 } },
    } as never);
    expect(doc.presets.A!.eqLowBands).toBe(1);
    expect(doc.presets.B!.eqLowBands).toBeUndefined();
  });

  it("a jelvény a nem lineáris mélyet csak akkor említi, ha igaz", () => {
    const at = (eqMode: number, eqLowBands: 0 | 1 | null) => bassBandsMinPhase({ eqMode, eqLowBands, maxQuality: null, quality: null });
    expect([at(1, 0), at(2, 0), at(3, 0), at(3, 1)]).toEqual([true, true, true, true]);
    expect([at(1, 1), at(2, 1), at(0, 0), at(2, null), at(3, null)]).toEqual([false, false, false, false, false]);
  });
});

// A motor valódi görbéje (`ee::Equalizer::response`, kFlagEqLinearBass), 40 Hz Q10 +9 dB, 62 Hz Q5 −6 dB, 1 kHz Q1 +3 dB:
// [EQ-mód, decramp, ráta, dB a REF_FREQS frekvenciákon]
const REF_FREQS = [20, 28, 36, 40, 45, 62, 100, 250, 1000, 3000];
const ENGINE_REF: [1 | 2, number, number, number[]][] = [
  [1, 0, 44100, [0.772, 1.353, 1.600, 1.455, 0.968, -1.927, -0.536, 0.162, 2.996, 0.345]],
  [1, 0, 48000, [0.773, 1.220, 1.338, 1.173, 0.727, -1.722, -0.570, 0.163, 2.996, 0.347]],
  [1, 0, 96000, [0.773, 1.220, 1.338, 1.173, 0.727, -1.722, -0.570, 0.163, 2.996, 0.353]],
  [1, 0, 192000, [0.773, 1.220, 1.338, 1.173, 0.727, -1.722, -0.570, 0.163, 2.996, 0.355]],
  [1, 0, 384000, [0.773, 1.220, 1.338, 1.173, 0.727, -1.722, -0.570, 0.163, 2.996, 0.355]],
  [1, 1, 44100, [0.327, 0.194, -0.021, -0.157, -0.347, -0.997, -0.821, 0.164, 2.990, 0.353]],
  [1, 1, 48000, [0.493, 0.394, 0.231, 0.126, -0.026, -0.600, -0.779, 0.164, 2.988, 0.353]],
  [1, 1, 96000, [0.773, 1.220, 1.338, 1.173, 0.727, -1.722, -0.570, 0.163, 2.996, 0.353]],
  [1, 1, 192000, [0.773, 1.220, 1.338, 1.173, 0.727, -1.722, -0.570, 0.163, 2.996, 0.355]],
  [1, 1, 384000, [0.773, 1.220, 1.338, 1.173, 0.727, -1.722, -0.570, 0.163, 2.996, 0.355]],
  [1, 2, 44100, [0.665, 0.557, 0.420, 0.343, 0.242, -0.110, -0.493, 0.165, 2.979, 0.355]],
  [1, 2, 48000, [-0.350, -0.432, -0.528, -0.578, -0.640, -0.812, -0.747, 0.166, 2.975, 0.355]],
  [1, 2, 96000, [0.493, 0.394, 0.231, 0.126, -0.026, -0.600, -0.779, 0.164, 2.988, 0.355]],
  [1, 2, 192000, [0.773, 1.220, 1.338, 1.173, 0.727, -1.722, -0.570, 0.163, 2.996, 0.355]],
  [1, 2, 384000, [0.773, 1.220, 1.338, 1.173, 0.727, -1.722, -0.570, 0.163, 2.996, 0.355]],
  [1, 3, 44100, [-0.379, -0.414, -0.456, -0.478, -0.506, -0.590, -0.591, 0.166, 2.964, 0.355]],
  [1, 3, 48000, [-0.583, -0.603, -0.625, -0.637, -0.651, -0.688, -0.622, 0.164, 2.958, 0.356]],
  [1, 3, 96000, [0.493, 0.394, 0.231, 0.126, -0.026, -0.600, -0.779, 0.164, 2.988, 0.355]],
  [1, 3, 192000, [0.773, 1.220, 1.338, 1.173, 0.727, -1.722, -0.570, 0.163, 2.996, 0.355]],
  [1, 3, 384000, [0.773, 1.220, 1.338, 1.173, 0.727, -1.722, -0.570, 0.163, 2.996, 0.355]],
  [2, 0, 44100, [0.548, 1.183, 1.639, 1.600, 1.193, -1.987, -0.499, 0.162, 2.997, 0.345]],
  [2, 0, 48000, [0.594, 0.949, 0.959, 0.736, 0.225, -2.146, -0.525, 0.162, 2.996, 0.347]],
  [2, 0, 96000, [0.594, 0.949, 0.959, 0.736, 0.225, -2.146, -0.525, 0.163, 2.996, 0.353]],
  [2, 0, 192000, [0.594, 0.949, 0.959, 0.736, 0.225, -2.146, -0.525, 0.163, 2.996, 0.355]],
  [2, 0, 384000, [0.594, 0.949, 0.959, 0.736, 0.225, -2.146, -0.525, 0.163, 2.996, 0.355]],
];
const REF_BANDS = [band(40, 9, 10), band(62, -6, 5), band(1000, 3, 1)];

describe("K21: az előerősítés a szóló görbét követi", () => {
  it("a felület kernelképlete a motor görbéjét adja, minden rátán és decrampnál", () => {
    expect(ENGINE_REF.length).toBeGreaterThan(0);
    for (const [mode, decramp, sr, db] of ENGINE_REF) {
      const gain = linearKernelGainDb(compileBands(REF_BANDS, sr), sr, { mode, oversampling: decrampFactor(decramp, sr) });
      REF_FREQS.forEach((f, i) => {
        expect(Math.abs(gain(f) - db[i]!), `mód ${mode}, decramp ${decramp}, ${sr} Hz, ${f} Hz`).toBeLessThan(0.15);
      });
    }
  });

  it("az ajánlott előerősítés a simított csúcsból jön; ha a névleges görbe is megszólalhat, abból", () => {
    const boost = [band(40, 9, 10)];
    const exact = computeAutoPreamp(boost, [], false, 48000).recommendedPreamp;
    const kernel = { mode: 2 as const, oversampling: 1, alsoExact: false };
    const smooth = computeAutoPreamp(boost, [], false, 48000, kernel).recommendedPreamp;
    expect(exact).toBeLessThanOrEqual(-9);
    expect(smooth).toBeGreaterThan(exact + 2);
    expect(computeAutoPreamp(boost, [], false, 48000, { ...kernel, alsoExact: true }).recommendedPreamp).toBe(exact);
    // Széles, magasabb sávnál a kernel nem változtat
    const wide = [band(2000, 6, 1)];
    expect(computeAutoPreamp(wide, [], false, 48000, kernel).peakDb).toBeCloseTo(
      evalCompiledAt(compileBands(wide, 48000), 2000, 48000).magDb, 1);

    const st = { eqMode: 2, eqLowBands: 1 as const, decramp: 0, maxQuality: null, quality: null };
    expect(linearKernelOf(st, 48000)).toEqual({ mode: 2, oversampling: 1, alsoExact: false });
    expect(linearKernelOf({ ...st, eqLowBands: 0 }, 48000)).toBeNull();
    expect(linearKernelOf({ ...st, eqMode: 3 }, 48000)).toBeNull();
  });

  it("pontosra váltva a védelem a nagyobb csúcshoz igazítja és elküldi az előerősítést", () => {
    engineState({ eqMode: 2, eqLowBands: 1 });
    useDspStore.setState({ bands: [band(40, 9, 10)], bandsR: [], eqSplit: false, preamp: -4, preampOrigin: "profile" });
    act(() => useDspStore.getState().setEqLowBands(0));
    const msg = sent.find((m) => m.type === "set_preamp") as { val: number } | undefined;
    expect(msg?.val).toBeLessThanOrEqual(-9);
    expect(useDspStore.getState().preamp).toBe(msg?.val);
  });
});

describe("K21: basszus-összhang", () => {
  const model: BassJointModel = {
    left: { bands: [{ type: 1, mode: 0, slope: 0, freq: 45, gain: -4, q: 6 }] },
    right: { bands: [{ type: 1, mode: 0, slope: 0, freq: 45, gain: -4, q: 6 }] },
    loo: null,
    preamp_db: 0,
  } as never;
  const res = (chosen: "min_phase" | "linear_phase") =>
    ({ chosen, f_lo: 20, f_hi: 250, min_phase: model, linear_phase: model, preamp_db: 0 }) as unknown as AnalysisBassJointResult;
  const cur = (eqMode: number, eqLowBands: 0 | 1 | null): EqState => ({
    bands: [], bandsR: [], eqSplit: false, preamp: 0, eqMode, eqLowBands, eqOn: true, convOn: false,
  });

  it("a lineáris fázisú javaslat „Végig lineáris” mély sávokkal készült: azzal alkalmazódik, és ezt előre kiírja", () => {
    const plan = planBassJointApply(res("linear_phase"), cur(0, 0))!;
    expect(plan.eqLowBands).toBe(1);
    expect(plan.lowBandsChange).toBe(true);
    expect(planBassJointApply(res("linear_phase"), cur(2, 1))!.lowBandsChange).toBe(false);
    expect(planBassJointApply(res("min_phase"), cur(2, 0))!.eqLowBands).toBeNull();
    expect(planBassJointApply(res("linear_phase"), cur(0, null))!.eqLowBands).toBeNull();
    const now = { ...cur(2, 1), bands: plan.bandsL, bandsR: plan.bandsR, eqSplit: true };
    expect(appliedState(plan, now)).toBe("active");
    expect(appliedState(plan, { ...now, eqLowBands: 0 })).not.toBe("active");
    expect(translate("hu", "bj.plan.lowBandsLinear")).toContain("Végig lineáris");
  });
});
