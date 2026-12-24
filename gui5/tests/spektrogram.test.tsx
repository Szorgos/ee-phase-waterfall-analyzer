/**
 * Spektrogram nézet: a két gyorsgomb kérése, a színskála, a „hol a legerősebb” vonal, a két képállás leképezése.
 * A `spectrogram_left.json` és a `resonances_left.json` a valódi motor válasza (lásd zaj-vagy-zenges.test.tsx).
 */
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisResonancesResult, AnalysisSpectrogramResult, ClientMessage } from "@/ws/protocol";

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
}));

import { heatPosition } from "@/components/chart/heatParts";
import { cleanSpectrogram, DECAY_BANDS, peakTimes, spectrogramMarks, spectrogramRequest, stepCell } from "@/dsp/noiseRing";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { HEAT_STOPS, heatColors } from "@/theme/heatRamp";
import { layoutOf } from "@/views/measure/spectrogramPaint";
import { readMeasurePrefs, useMeasureStore } from "@/views/measure/measureStore";
import { click, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const fx = <T,>(n: string): T => JSON.parse(fs.readFileSync(path.resolve(__dirname, "fixtures/room-analysis", n), "utf8")) as T;
const SPEC = fx<AnalysisSpectrogramResult>("spectrogram_left.json");
const RES = fx<AnalysisResonancesResult>("resonances_left.json");
const POINT = SPEC.point_id;
const CAPS = ["library", "room_analysis", "room_resonances", "room_spectrogram"];

type Req = Extract<ClientMessage, { type: "analysis_request"; point_id: number }>;
const reqs = () => sent.filter((m) => m.type === "analysis_request") as Req[];
const lastReq = () => reqs()[reqs().length - 1]!;
const deliver = (msg: object) => act(() => useToolsStore.getState().ingestServerMessage({ ...msg, req: lastReq().req } as never));

let container: HTMLDivElement;
let root: Root;
beforeAll(loadI18nAndRo);
beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useDspStore.setState({ caps: CAPS });
  useToolsStore.setState((prev) => ({
    room: {
      ...prev.room,
      result: { channel: "left", point_count: 1 } as never,
      pointCount: 1,
      points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: true }],
      analysis: {},
      measureError: null,
      sweepRunning: false,
      pointsSyncing: false,
    },
  }));
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});
afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

const open = () => {
  resetMeasure("spectrogram");
  renderMeasure(root);
};
const cursor = () => q("room-spectrum-time-cursor")!.textContent!;
const key = (k: string, shiftKey = false) =>
  act(() => {
    q("room-spectrum-time-wrap")!.dispatchEvent(new KeyboardEvent("keydown", { key: k, shiftKey, bubbles: true, cancelable: true }));
  });

describe("Kérés és tartomány", () => {
  it("alapból a teljes tartományt kéri, a motor cellakorlátján belül; utána a feliratokhoz a listát", () => {
    open();
    expect(lastReq()).toMatchObject({ kind: "spectrogram", f_min: 20, f_max: 20000, points: 240, slices: 125 });
    expect(lastReq().points! * lastReq().slices!).toBeLessThanOrEqual(30000);
    deliver(SPEC);
    expect(lastReq().kind).toBe("resonances");
    expect("f_min" in lastReq()).toBe(false);
    deliver(RES);
    expect(reqs()).toHaveLength(2);
    expect(q("room-spectrum-time")).not.toBeNull();
  });

  it("„Mély (10–200 Hz)”: új kérés a saját tartományával; visszaváltva a meglévő kép jön, kérés nélkül", () => {
    open();
    deliver(SPEC);
    deliver(RES);
    expect(q("spec-band-full")?.textContent).toBe("Teljes (20 Hz – 20 kHz)");
    click(q("spec-band-low"));
    expect(q("spec-band-low")?.textContent).toBe("Mély (10–200 Hz)");
    expect(q("spec-band-low")?.getAttribute("aria-pressed")).toBe("true");
    expect(lastReq()).toMatchObject({ kind: "spectrogram", f_min: 10, f_max: 200, points: 240, slices: 125 });
    expect(q("room-spectrum-time-state")?.getAttribute("data-state")).toBe("loading");
    deliver(SPEC);
    expect(q("room-spectrum-time")).not.toBeNull();
    const n = reqs().length;
    click(q("spec-band-full"));
    expect(q("room-spectrum-time")).not.toBeNull();
    expect(reqs()).toHaveLength(n);
  });

  it("a „Zaj vagy zengés” kisebb képe a saját kérésével megy (nem a Spektrogramé)", () => {
    resetMeasure("noise");
    renderMeasure(root);
    deliver(RES);
    expect(lastReq()).toMatchObject({ kind: "spectrogram", f_min: 20, f_max: 500, points: 120, slices: 120 });
    expect(spectrogramRequest(DECAY_BANDS.low)).not.toEqual(spectrogramRequest(undefined));
  });

  it("képesség nélkül nincs ilyen nézet; a zengéslista képessége nélkül a kép attól még elkészül", () => {
    useDspStore.setState({ caps: ["library", "room_analysis"] });
    open();
    expect(q("meas-view-spectrogram")).toBeNull();
    expect(q("meas-stage")?.getAttribute("data-view")).toBe("response");
    act(() => useDspStore.setState({ caps: ["library", "room_analysis", "room_spectrogram"] }));
    expect(lastReq().kind).toBe("spectrogram");
    deliver(SPEC);
    expect(reqs()).toHaveLength(1);
    expect(q("room-spectrum-time")).not.toBeNull();
  });

  it("a beállítások megmaradnak; ismeretlen tárolt érték helyett az alap", () => {
    open();
    click(q("spec-band-low"));
    click(q("heat-scale-mono"));
    expect(readMeasurePrefs()).toMatchObject({ specBand: "low", heatScale: "mono", specPeaks: true });
    localStorage.setItem("aqulify_measure_view", JSON.stringify({ specBand: "x", heatScale: 3, specPeaks: "y" }));
    expect(readMeasurePrefs()).toMatchObject({ specBand: "full", heatScale: "multi", specPeaks: true });
  });
});

describe("Színskála", () => {
  const lum = (h: string) => {
    const lin = [1, 3, 5].map((i) => parseInt(h.slice(i, i + 2), 16) / 255).map((v) => (v <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4));
    const y = 0.2126 * lin[0]! + 0.7152 * lin[1]! + 0.0722 * lin[2]!;
    return y > 0.008856 ? 116 * Math.cbrt(y) - 16 : 903.3 * y;
  };
  /** Színtévesztés közelítése (vörös- és zöldhiány, Viénot 1999): a sorrendnek ott is meg kell maradnia. */
  const cvd = (h: string, m: number[][]) => {
    const rgb = [1, 3, 5].map((i) => (parseInt(h.slice(i, i + 2), 16) / 255) ** 2.2);
    const o = m.map((r) => Math.max(0, Math.min(1, r[0]! * rgb[0]! + r[1]! * rgb[1]! + r[2]! * rgb[2]!)));
    return `#${o.map((v) => Math.round(255 * v ** (1 / 2.2)).toString(16).padStart(2, "0")).join("")}`;
  };

  it("a többszínű skála világossága minden lépésben nő, széles tartományban, színtévesztéssel is", () => {
    const l = heatColors("multi", { bg: "#000000", strong: "#ffffff", series: ["#5599ff"] }, 64);
    expect(l[0]).toBe(HEAT_STOPS[0]);
    expect(l[63]).toBe(HEAT_STOPS[HEAT_STOPS.length - 1]);
    const variants = {
      eredeti: l,
      voroshiany: l.map((h) => cvd(h, [[0.11238, 0.88762, 0], [0.11238, 0.88762, 0], [0.00401, -0.00401, 1]])),
      zoldhiany: l.map((h) => cvd(h, [[0.29275, 0.70725, 0], [0.29275, 0.70725, 0], [-0.02234, 0.02234, 1]])),
    };
    for (const [name, v] of Object.entries(variants)) {
      const y = v.map(lum);
      for (let i = 1; i < y.length; i++) expect(y[i]! - y[i - 1]!, `${name} ${i}: ${y[i - 1]} → ${y[i]}`).toBeGreaterThan(name === "eredeti" ? 0.5 : -0.35);
      expect(y[63]! - y[0]!, name).toBeGreaterThan(80);
    }
  });

  it("több szín: a szomszédos állomások jól elkülönülnek", () => {
    const rgb = HEAT_STOPS.map((h) => [1, 3, 5].map((i) => parseInt(h.slice(i, i + 2), 16)));
    for (let i = 1; i < rgb.length; i++) expect(Math.hypot(...rgb[i]!.map((v, k) => v - rgb[i - 1]![k]!)), HEAT_STOPS[i]).toBeGreaterThan(35);
  });

  it("a szint helye a skálán: 0 dB a teteje, −60 dB és alatta az alja", () => {
    expect([0, -30, -60, -120, 5].map(heatPosition)).toEqual([1, 0.5, 0, 0, 1]);
  });

  it("a választó mindkét skálát adja, felirattal", () => {
    open();
    expect(q("heat-scale-multi")?.getAttribute("aria-pressed")).toBe("true");
    click(q("heat-scale-mono"));
    expect(useMeasureStore.getState().heatScale).toBe("mono");
    expect(q("heat-scale-mono")?.textContent).toBe("Egyszínű (téma)");
  });
});

describe("„Hol a legerősebb”", () => {
  const base = { type: "analysis_result", kind: "spectrogram", point_id: 1, channel: "left", sr: 48000, pre_ms: 100, pre_min_hz: 50 } as const;
  const S: AnalysisSpectrogramResult = {
    ...base,
    t_ms: [-50, 0, 50, 100],
    f: [20, 40, 80, 160],
    win_ms: [400, 250, 125, 62],
    // 20 Hz: 50 ms-nál; 40 Hz: a hang előtti (hangosabb) zaj nem számít; 80 Hz: állandó zaj; 160 Hz: nincs adat
    db: [
      [null, -5, -20, null],
      [-9, -10, -20, null],
      [-3, -12, -19, null],
      [-6, -30, -20, null],
    ],
    noise_db: [-60, -50, -20, -60],
  };

  it("ismert bemenetre a legnagyobb szint ideje, csak a megérkezéstől; állandó zajnál és adat nélkül nincs érték", () => {
    expect(peakTimes(S)).toEqual([50, 0, null, null]);
    const { noise_db: _n, ...noNoise } = S;
    expect(peakTimes(noNoise as AnalysisSpectrogramResult)).toEqual([50, 0, 50, null]);
  });

  it("a valódi válaszon: a 37 Hz-es zengés a hang után nem sokkal a legerősebb", () => {
    const p = peakTimes(SPEC);
    const at = (hz: number) => p[SPEC.f.reduce((b, f, i) => (Math.abs(f - hz) < Math.abs(SPEC.f[b]! - hz) ? i : b), 0)];
    expect(at(37)).toBeGreaterThanOrEqual(0);
    expect(at(37)!).toBeLessThan(200);
    expect(p).toHaveLength(SPEC.f.length);
  });

  it("a kurzor kimondja; kikapcsolva eltűnik", () => {
    open();
    deliver(SPEC);
    expect(cursor()).toContain("legerősebb: ");
    click(q("spec-peaks"));
    expect(cursor()).not.toContain("legerősebb");
  });
});

describe("Feliratok a képen", () => {
  it("a biztos zajok, a megbízható és a nagyon kiemelkedő zengések; a bizonytalan zaj és a kis bizonytalan csúcs nem", () => {
    const n = RES.noises[0]!;
    const m = RES.items.find((x) => x.reliable)!;
    const r: AnalysisResonancesResult = {
      ...RES,
      noises: [n, { ...n, hz: 189, mains_hz: null, harmonic: null, uncertain: true }],
      items: [
        { ...m, hz: 60, level_db: 2 },
        { ...m, hz: 38, level_db: 9, reliable: false, flags: ["no_decay"] },
        { ...m, hz: 128, level_db: 3, reliable: false, flags: ["overlap"] },
        { ...m, hz: 99, level_db: 8, reliable: false, flags: ["near_noise"] },
      ],
    };
    expect(spectrogramMarks(r).map((x) => [x.hz, x.noise !== null, x.sure])).toEqual([
      [n.hz, true, true],
      [38, false, false],
      [60, false, true],
    ]);
    expect(spectrogramMarks(null)).toEqual([]);
  });
});

describe("A kép két állása", () => {
  it("fekvő frekvencia: balról jobbra a frekvencia, felfelé az idő; a csend alul", () => {
    const L = layoutOf(SPEC, 1000, 500, "freq");
    expect(L.posF(20)).toBeCloseTo(L.plot.l, 0);
    expect(L.posF(SPEC.f[SPEC.f.length - 1]!)).toBeCloseTo(L.plot.l + L.plot.w, 0);
    expect(L.posT(400)).toBeLessThan(L.posT(0));
    expect(L.silence!.y).toBeGreaterThanOrEqual(L.plot.t + L.plot.h);
    expect(L.cellAt(L.plot.l + 5, L.silence!.y + 5).ti).toBe(-1);
  });

  it("fekvő idő: balról jobbra az idő, felfelé a frekvencia; a csend balra", () => {
    const L = layoutOf(SPEC, 1000, 500, "time");
    expect(L.posT(400)).toBeGreaterThan(L.posT(0));
    expect(L.posF(200)).toBeLessThan(L.posF(50));
    expect(L.silence!.x + L.silence!.w).toBeLessThanOrEqual(L.plot.l);
  });

  it("a cella közepe és a mutató helye mindkét állásban ugyanazt a cellát adja", () => {
    for (const axis of ["time", "freq"] as const) {
      const L = layoutOf(SPEC, 900, 420, axis);
      for (const c of [{ ti: 0, fi: 0 }, { ti: 40, fi: 77 }, { ti: SPEC.t_ms.length - 1, fi: SPEC.f.length - 1 }, { ti: -1, fi: 30 }]) {
        expect(L.cellAt(...L.center(c)), `${axis} ${JSON.stringify(c)}`).toEqual(c);
      }
    }
  });

  it("a nyilak a képen látható irányba lépnek", () => {
    const c = { ti: 20, fi: 30 };
    expect(stepCell(SPEC, c, "ArrowRight", false, "freq")).toEqual({ ti: 20, fi: 31 });
    expect(stepCell(SPEC, c, "ArrowUp", true, "freq")).toEqual({ ti: 30, fi: 30 });
    expect(stepCell(SPEC, { ti: 0, fi: 3 }, "ArrowDown", false, "freq")).toEqual({ ti: -1, fi: 3 });
    expect(stepCell(SPEC, c, "End", false, "freq")).toEqual({ ti: 20, fi: SPEC.f.length - 1 });
    open();
    deliver(SPEC);
    key("Home");
    expect(cursor()).toMatch(/^20 Hz · /);
    for (let i = 0; i < 20; i++) key("ArrowDown", true);
    expect(cursor()).toContain("Csend a mérés előtt");
  });

  it("20 Hz alatt a csendnek nincs mért szintje: „nem dönthető el”", () => {
    const low = { ...SPEC, f: SPEC.f.map((_, i) => 10 * 20 ** (i / (SPEC.f.length - 1))) };
    const c = cleanSpectrogram(low);
    low.f.forEach((f, i) => expect(c.noise_db![i] === null, `${f}`).toBe(f < 19.9));
    expect(cleanSpectrogram(SPEC).noise_db).toEqual(SPEC.noise_db);
  });
});
