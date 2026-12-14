import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { computeAutoPreamp, computePreampGuard } from "@/dsp/eqMath";
import { eqCurveExtent, fitDbView, visibleUBounds } from "@/dsp/eqView";
import { makeFreqAxis } from "@/dsp/freqAxis";
import type { PresetsDoc } from "@/dsp/presets";
import type { EqBandPayload } from "@/ws/protocol";

// A valódi store és importlogika fut; csak a WS-küldés helyett gyűjtjük az üzeneteket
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

import { applyImportedConfig, type NormalizedImportResult } from "@/dsp/importApply";
import { useDspStore } from "@/store/dspStore";

const bell = (freq: number, gain: number, q = 1): EqBandPayload => ({
  type: 1,
  mode: 0,
  slope: 0,
  freq,
  gain,
  q,
  width: 4,
});

/** A `tests/data/import/01-parametrikus.txt` sávjai, ahogy az import_parser.js adja (APO-mód, 6) */
const PARAMETRIKUS_01: EqBandPayload[] = [
  { type: 1, mode: 6, slope: 0, freq: 65, gain: 5.8, q: 1.41, width: 4 },
  { type: 1, mode: 6, slope: 0, freq: 120, gain: -8.5, q: 4.2, width: 4 },
  { type: 5, mode: 6, slope: 0, freq: 105, gain: 3.0, q: 0.7, width: 4 },
  { type: 3, mode: 6, slope: 0, freq: 10000, gain: -2.0, q: 0.71, width: 4 },
];

const parsed = (bands: EqBandPayload[], preamp: number | null): NormalizedImportResult => ({
  preamp,
  bandsL: bands,
  bandsR: [],
  eqSplit: false,
  delayLMs: 0,
  delayRMs: 0,
  convL: null,
  convR: null,
  skipped: [],
  format: "APO Parametric EQ",
});

const lastOf = (type: string) => [...sent].reverse().find((m) => m.type === type);

/** A lánc kimenetének csúcsa (görbecsúcs + preamp) a store mostani állapotára */
function netPeak(): number {
  const s = useDspStore.getState();
  return computeAutoPreamp(s.bands, s.bandsR, s.eqSplit, 48000).peakDb + s.preamp;
}

beforeEach(() => {
  vi.useFakeTimers();
  localStorage.clear();
  sent.length = 0;
  useDspStore.setState({
    bands: [],
    bandsR: [],
    eqSplit: false,
    eqActiveChannel: "L",
    preamp: 0,
    preampOrigin: "clean",
    modules: { ...useDspStore.getState().modules, eq: true, limiter: false },
    presetsDoc: { version: 1, active: null, presets: {} },
    editZone: 0,
    eqAutoFit: true,
    eqDbRange: 12,
    eqDbCenter: 0,
    eqZoomX: 1,
    eqPanCenterU: 0.5,
    eqFreqRange: "1-24k",
    showEqCurve: true,
  });
});

afterEach(() => {
  vi.runOnlyPendingTimers();
  vi.useRealTimers();
});

describe("computePreampGuard (a 4.x drawEq-szabálya)", () => {
  it("elég kézi preampot nem bánt", () => {
    const g = computePreampGuard([bell(100, 6)], [], false, -9, "manual");
    expect(g.changed).toBe(false);
    expect(g.preamp).toBe(-9);
    expect(g.origin).toBe("manual");
  });

  it("kevés preampnál automatikusra vált és a görbecsúcs alá viszi", () => {
    const g = computePreampGuard([bell(100, 10)], [], false, -2, "profile");
    expect(g.changed).toBe(true);
    expect(g.origin).toBe("auto");
    expect(g.preamp).toBeLessThanOrEqual(-10);
    expect(g.peakDb + g.preamp).toBeLessThanOrEqual(0);
  });

  it("automatikus módban a görbét követi visszafelé is, legfeljebb 0 dB-ig", () => {
    const down = computePreampGuard([bell(100, 4)], [], false, -10.5, "auto");
    expect(down.changed).toBe(true);
    expect(down.preamp).toBeGreaterThan(-10.5);
    expect(down.peakDb + down.preamp).toBeLessThanOrEqual(0);
    const flat = computePreampGuard([bell(100, -6)], [], false, -4.5, "auto");
    expect(flat.preamp).toBe(0);
    expect(flat.origin).toBe("clean");
  });
});

describe("Import: a fájl preampja nem engedhet túlvezérlést", () => {
  it("01-parametrikus.txt: a -6,2 dB kevés, -8,5 dB lesz (mint a régi felületen), és a set_eq is ezt viszi", async () => {
    const res = await applyImportedConfig(parsed(PARAMETRIKUS_01, -6.2), {
      resetOtherModules: true,
      kind: "manual",
      presetName: "01",
    });
    expect(res.ok).toBe(true);
    expect(res.finalPreamp).toBeCloseTo(-8.5, 5);
    expect(res.guardedFilePreamp).toBeCloseTo(-6.2, 5);
    expect(res.preampSource).toBe("guard");
    expect(res.limiterArmed).toBe(true);
    expect(lastOf("set_eq")?.preamp).toBeCloseTo(-8.5, 5);
    expect(useDspStore.getState().preamp).toBeCloseTo(-8.5, 5);
    expect(useDspStore.getState().preampOrigin).toBe("auto");
    expect(useDspStore.getState().modules.limiter).toBe(true);
    expect(netPeak()).toBeLessThanOrEqual(0);
  });

  it("elég nagy fájl-preamp marad (gyári érték)", async () => {
    const res = await applyImportedConfig(parsed(PARAMETRIKUS_01, -9), {
      resetOtherModules: true,
      kind: "manual",
      presetName: "01b",
    });
    expect(res.finalPreamp).toBe(-9);
    expect(res.guardedFilePreamp).toBeNull();
    expect(res.preampSource).toBe("factory");
    expect(useDspStore.getState().preampOrigin).toBe("profile");
  });

  it("import után az „Auto” skála a betöltött görbét mutatja (nem marad ±12)", async () => {
    await applyImportedConfig(parsed([bell(60, 16, 0.7)], -2), {
      resetOtherModules: true,
      kind: "manual",
      presetName: "big",
    });
    const s = useDspStore.getState();
    // A sávpont (+16 dB) és a preamppal rajzolt görbe is elfér: center ± range/0.9
    expect(s.eqDbCenter + s.eqDbRange / 0.9).toBeGreaterThanOrEqual(16);
    expect(s.eqDbCenter - s.eqDbRange / 0.9).toBeLessThanOrEqual(s.preamp);
    expect(s.eqDbRange).not.toBe(12);
  });

  it("kikapcsolt „Auto” mellett import után a skála nem változik", async () => {
    useDspStore.setState({ eqAutoFit: false, eqDbRange: 6, eqDbCenter: 0 });
    await applyImportedConfig(parsed([bell(60, 16, 0.7)], -2), {
      resetOtherModules: true,
      kind: "manual",
      presetName: "big",
    });
    expect(useDspStore.getState().eqDbRange).toBe(6);
    expect(useDspStore.getState().eqDbCenter).toBe(0);
  });
});

describe("Kézi szerkesztés: a preamp követi a görbét", () => {
  it("sáv +10 → +16: a preamp lejjebb megy, ugyanabban a set_eq-ben, és a limiter bekapcsol", () => {
    useDspStore.setState({ bands: [bell(60, 10, 0.7)], preamp: -10.5, preampOrigin: "auto" });
    useDspStore.getState().updateActiveBands((prev) => prev.map((b) => ({ ...b, gain: 16 })), true);
    const s = useDspStore.getState();
    expect(s.preamp).toBeLessThanOrEqual(-16);
    expect(netPeak()).toBeLessThanOrEqual(0);
    expect(lastOf("set_eq")?.preamp).toBe(s.preamp);
    // Az előző preamp már negatív volt: a limitert nem kapcsolja újra (a 4.x is csak 0 dB átlépésekor)
    expect(s.modules.limiter).toBe(false);
  });

  it("kiemelés 0 dB-ről: automatikus preamp és limiter", () => {
    useDspStore.setState({ bands: [bell(1000, 0)] });
    useDspStore.getState().updateActiveBands((prev) => prev.map((b) => ({ ...b, gain: 8 })), true);
    const s = useDspStore.getState();
    expect(s.preamp).toBeLessThan(-7.5);
    expect(s.preampOrigin).toBe("auto");
    expect(s.modules.limiter).toBe(true);
    expect(lastOf("set_module_limiter")?.val).toBe(1);
  });

  it("automatikus preamp a kiemelés csökkentésekor visszafelé is követ", () => {
    useDspStore.setState({ bands: [bell(60, 16, 0.7)], preamp: -16.5, preampOrigin: "auto" });
    useDspStore.getState().updateActiveBands((prev) => prev.map((b) => ({ ...b, gain: 4 })), true);
    const s = useDspStore.getState();
    expect(s.preamp).toBeGreaterThan(-6);
    expect(netPeak()).toBeLessThanOrEqual(0);
  });

  it("elég nagy kézi preamp megmarad szerkesztés után is", () => {
    useDspStore.setState({ bands: [bell(60, 10, 0.7)], preamp: -20, preampOrigin: "manual" });
    useDspStore.getState().updateActiveBands((prev) => prev.map((b) => ({ ...b, gain: 12 })), true);
    expect(useDspStore.getState().preamp).toBe(-20);
    expect(useDspStore.getState().preampOrigin).toBe("manual");
  });

  it("kevés kézi preamp beírásakor a védelem felülírja (set_preamp a védett értéket viszi)", () => {
    useDspStore.setState({ bands: [bell(60, 10, 0.7)], preamp: -11, preampOrigin: "auto" });
    useDspStore.getState().setPreamp(-3, "manual");
    const s = useDspStore.getState();
    expect(s.preamp).toBeLessThanOrEqual(-10);
    expect(lastOf("set_preamp")?.val).toBe(s.preamp);
    expect(netPeak()).toBeLessThanOrEqual(0);
  });
});

describe("Profil betöltése", () => {
  it("kevés profil-preamp lejjebb megy, a limiter bekapcsol, a skála igazodik", () => {
    const doc: PresetsDoc = {
      version: 1,
      active: null,
      presets: { P: { kind: "manual", bands: [bell(60, 14, 0.7)], preamp: -2, eqMode: 0 } },
    };
    useDspStore.setState({ presetsDoc: doc });
    useDspStore.getState().selectPreset("P");
    const s = useDspStore.getState();
    expect(s.preamp).toBeLessThanOrEqual(-14);
    expect(netPeak()).toBeLessThanOrEqual(0);
    expect(lastOf("set_eq")?.preamp).toBe(s.preamp);
    expect(s.modules.limiter).toBe(true);
    expect(s.eqDbCenter + s.eqDbRange / 0.9).toBeGreaterThanOrEqual(14);
  });

  it("elég profil-preamp marad", () => {
    const doc: PresetsDoc = {
      version: 1,
      active: null,
      presets: { P: { kind: "manual", bands: [bell(100, 2)], preamp: -4, eqMode: 0 } },
    };
    useDspStore.setState({ presetsDoc: doc });
    useDspStore.getState().selectPreset("P");
    expect(useDspStore.getState().preamp).toBe(-4);
    expect(useDspStore.getState().preampOrigin).toBe("profile");
  });
});

describe("Skála-igazítás (fitDbView / eqCurveExtent, közös az „Auto” és az „Igazít” számára)", () => {
  it("fitDbView: a sáv a margóval elfér, legalább 2 dB magas", () => {
    const v = fitDbView(-10, 16);
    expect(v.center).toBe(3);
    expect(v.center + v.range / 0.9).toBeGreaterThanOrEqual(16);
    expect(v.center - v.range / 0.9).toBeLessThanOrEqual(-10);
    const flat = fitDbView(0, 0);
    expect(flat.range).toBeGreaterThanOrEqual(0.9);
    expect(flat.center).toBe(0);
  });

  it("eqCurveExtent az egymásra ható sávok összegét veszi (nem csak a sávpontokat)", () => {
    const axis = makeFreqAxis("1-24k");
    const { uMin, uMax } = visibleUBounds(1, 0.5);
    const ext = eqCurveExtent({
      activeBands: [bell(100, 8, 0.5), bell(120, 8, 0.5)],
      otherBands: null,
      preamp: 0,
      axis,
      uMin,
      uMax,
    });
    expect(ext.hi).toBeGreaterThan(12);
    expect(ext.lo).toBeGreaterThanOrEqual(-0.01);
  });

  it("„Igazít” (fitEqView) kikapcsolt „Auto” mellett is igazít, és az „Auto” állapotát nem változtatja", () => {
    useDspStore.setState({
      eqAutoFit: false,
      bands: [bell(100, 8, 0.5), bell(120, 8, 0.5)],
      preamp: -16.5,
    });
    useDspStore.getState().fitEqView();
    const s = useDspStore.getState();
    expect(s.eqAutoFit).toBe(false);
    expect(s.eqDbCenter + s.eqDbRange / 0.9).toBeGreaterThanOrEqual(8);
    expect(s.eqDbCenter - s.eqDbRange / 0.9).toBeLessThanOrEqual(-16.5);
  });
});
