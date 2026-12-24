/**
 * Spektrogram nézet: a két gyorsgomb kérése, a színskála, a „hol a legerősebb” vonal, a kép leképezése.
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

import { useChartPrefs } from "@/components/chart/chartPrefs";
import { axisLimits, resolveChartView, withAxisRange } from "@/components/chart/chartRange";
import { heatPosition } from "@/components/chart/heatParts";
import { PAD } from "@/components/chart/MeasureChart";
import { cleanSpectrogram, DECAY_BANDS, peakTimes, spectrogramMarks, spectrogramRequest, stepCell } from "@/dsp/noiseRing";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { HEAT_STOPS, heatColors, TEA_STOPS } from "@/theme/heatRamp";
import { NoiseRingView } from "@/views/measure/NoiseRingView";
import { layoutOf, paintSpectrogram } from "@/views/measure/spectrogramPaint";
import { SPECTROGRAM_CHART_ID, spectrogramAsk, spectrogramAxes, type SpectrogramWindow } from "@/views/measure/spectrogramRange";
import { SpectrogramView } from "@/views/measure/SpectrogramView";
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
  useChartPrefs.setState({ zoom: {} });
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
/** A tartomány állítása után a kérés rövid nyugalom után megy el. */
const settle = () => act(() => new Promise<void>((r) => setTimeout(r, 340)));
const setField = (id: string, value: string) =>
  act(() => {
    const el = q(id) as HTMLInputElement;
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, value);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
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

  it("„Mély (10–200 Hz)”: új kérés a saját tartományával, addig az előző kép marad; visszaváltva a meglévő kép jön, kérés nélkül", async () => {
    open();
    deliver(SPEC);
    deliver(RES);
    expect(q("spec-band-full")?.textContent).toBe("Teljes (20 Hz – 20 kHz)");
    click(q("spec-band-low"));
    expect(q("spec-band-low")?.textContent).toBe("Mély (10–200 Hz)");
    expect(q("spec-band-low")?.getAttribute("aria-pressed")).toBe("true");
    await settle();
    expect(lastReq()).toMatchObject({ kind: "spectrogram", f_min: 10, f_max: 200, points: 240, slices: 125 });
    expect(q("room-spectrum-time")).not.toBeNull();
    expect(q("room-spectrum-time-wrap")?.getAttribute("aria-busy")).toBe("true");
    deliver(SPEC);
    expect(q("room-spectrum-time-wrap")?.getAttribute("aria-busy")).toBeNull();
    const n = reqs().length;
    click(q("spec-band-full"));
    await settle();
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
    click(q("heat-scale-multi"));
    expect(readMeasurePrefs()).toMatchObject({ heatScale: "multi", specPeaks: true });
    expect(JSON.parse(localStorage.getItem("aqulify_chart_ranges")!)[SPECTROGRAM_CHART_ID].x).toEqual([10, 200]);
    localStorage.setItem("aqulify_measure_view", JSON.stringify({ heatScale: 3, specPeaks: "y" }));
    expect(readMeasurePrefs()).toMatchObject({ heatScale: "tea", specPeaks: true });
  });
});

describe("„Tartomány”: frekvencia, idő és szint", () => {
  const openPanel = async () => {
    open();
    deliver(SPEC);
    deliver(RES);
    await act(async () => q("room-spectrum-time-range")!.click());
    expect(q("room-spectrum-time-range-panel")).not.toBeNull();
  };

  it("idő: a beírt végig kér; gépelés közben csak egy kérés megy el, a köztes értékekre nem", async () => {
    await openPanel();
    const n = reqs().length;
    for (const v of ["80", "800", "600"]) setField("room-spectrum-time-range-t-hi", v);
    expect(reqs()).toHaveLength(n);
    await settle();
    expect(reqs()).toHaveLength(n + 1);
    expect(lastReq()).toMatchObject({ kind: "spectrogram", range_ms: 600, f_min: 20, f_max: 20000 });
    // a kurzor a látható részen marad
    for (let i = 0; i < 20; i++) key("ArrowDown", true);
    const ms = SPEC.t_ms[Number(q("room-spectrum-time-wrap")!.getAttribute("data-cell")!.split(",")[0])]!;
    expect(ms).toBeGreaterThan(590);
    expect(ms).toBeLessThanOrEqual(600);
  });

  it("frekvencia: ugyanazt az állapotot állítja, mint a két gyorsgomb; más tartománynál egyik gomb sincs benyomva", async () => {
    await openPanel();
    setField("room-spectrum-time-range-x-hi", "500");
    expect(["low", "full"].map((b) => q(`spec-band-${b}`)?.getAttribute("aria-pressed"))).toEqual(["false", "false"]);
    await settle();
    expect(lastReq()).toMatchObject({ f_min: 20, f_max: 500 });
    click(q("spec-band-low")); // az ablakon kívüli kattintás be is zárja
    if (!q("room-spectrum-time-range-panel")) await act(async () => q("room-spectrum-time-range")!.click());
    expect((q("room-spectrum-time-range-x-hi") as HTMLInputElement).value).toBe("200");
  });

  it("szint: a színskála két végét állítja, új kérés nélkül", async () => {
    await openPanel();
    const n = reqs().length;
    setField("room-spectrum-time-range-y-lo", "-40");
    await settle();
    expect(reqs()).toHaveLength(n);
    expect(heatPosition(-20, [-40, 0])).toBe(0.5);
    expect(heatPosition(-50, [-40, 0])).toBe(0);
  });

  it("a kért rész a látható tartományt mindig lefedi, a motor határain belül, három jegyre kerekítve", () => {
    const w = (x: [number, number], t: [number, number]): SpectrogramWindow => ({ x, t, y: [-60, 0] });
    expect(spectrogramAsk(w([10, 200], [0, 1000]))).toEqual({ band: { fMin: 10, fMax: 200 }, rangeMs: 1000 });
    expect(spectrogramAsk(w([23.456, 1234.5], [100, 333.3]))).toEqual({ band: { fMin: 23.4, fMax: 1240 }, rangeMs: 334 });
    expect(spectrogramAsk(w([10, 20000], [0, 20]))).toEqual({ band: { fMin: 10, fMax: 20000 }, rangeMs: 50 });
    for (const f of [10, 20, 47, 63, 128, 200, 500, 7300, 20000]) expect(spectrogramAsk(w([f / 1.0001 < 10 ? 10 : f, 20000], [0, 1000])).band.fMin).toBe(f);
  });

  it("a kirajzolt tengely a beállított tartomány; az idő legfeljebb az adat végéig ér; 0 fölött a hang előtti rész nem látszik", () => {
    const L = layoutOf(SPEC, 900, 400, { x: [30, 300], t: [200, 1000], y: [-60, 0] });
    expect(L.f).toEqual([30, 300]);
    expect(L.t).toEqual([200, SPEC.t_ms[SPEC.t_ms.length - 1]]);
    expect(L.posF(30)).toBeCloseTo(L.plot.l, 6);
    expect(L.posF(300)).toBeCloseTo(L.plot.l + L.plot.w, 6);
    expect(L.posT(200)).toBeCloseTo(L.plot.t, 6);
    for (const [px, py] of [[0, L.plot.t], [2000, 2000], [400, 200]] as const) {
      const c = L.cellAt(px, py);
      expect(SPEC.f[c.fi]!).toBeGreaterThanOrEqual(30);
      expect(SPEC.f[c.fi]!).toBeLessThanOrEqual(300);
      expect(SPEC.t_ms[c.ti]!).toBeGreaterThanOrEqual(200);
    }
    expect(layoutOf(SPEC, 900, 400, { x: [20, 500], t: [0, 1000], y: [-60, 0] }).t[0]).toBe(SPEC.t_ms[0]);
    // a legfelső látható sor fölött a csend sávja van, onnan vissza is lehet lépni
    const up = stepCell(SPEC, { ti: L.cells.t[0], fi: 40 }, "ArrowUp", false, L.cells)!;
    expect(up.ti).toBe(-1);
    expect(stepCell(SPEC, up, "ArrowDown", false, L.cells)!.ti).toBe(L.cells.t[0]);
  });

  it("legfeljebb hat beállított tartomány képe marad meg a tárolóban", async () => {
    open();
    deliver(SPEC);
    deliver(RES);
    for (let i = 0; i < 9; i++) {
      act(() => useToolsStore.getState().requestRoomAnalysis(POINT, "left", "spectrogram", "octave", { band: { fMin: 20 + i, fMax: 500 }, rangeMs: 1000 }));
      deliver(SPEC);
    }
    const keys = Object.keys(useToolsStore.getState().room.analysis);
    expect(keys.filter((k) => k.includes("spectrogram-b"))).toHaveLength(6);
    expect(keys.some((k) => k.includes("b28-500"))).toBe(true);
    expect(keys.some((k) => k.endsWith(":resonances"))).toBe(true);
  });
});

describe("Önálló összetevőként, a Mérés színpada nélkül", () => {
  it("a Spektrogram és a „Zaj vagy zengés” egy oldalon: egyszerre egy kérés megy, ismétlés nélkül, és mindkettő elkészül", () => {
    resetMeasure("response");
    act(() =>
      root.render(
        <>
          <SpectrogramView />
          <NoiseRingView />
        </>
      )
    );
    expect(q("meas-stage")).toBeNull();
    for (let i = 0; i < 6 && reqs().length > i; i++) {
      expect(reqs()).toHaveLength(i + 1);
      deliver(lastReq().kind === "spectrogram" ? SPEC : RES);
    }
    const asked = reqs().map((r) => (r.kind === "spectrogram" ? `${r.kind} ${(r as { f_max?: number }).f_max}` : r.kind));
    expect([...asked].sort()).toEqual(["resonances", "spectrogram 20000", "spectrogram 500"]);
    for (const id of ["room-spectrum-time", "room-spectrogram", "noise-advice"]) expect(q(id), id).not.toBeNull();
  });

  it("közös frekvenciatengely: a tartományt a fölötte álló grafikon adja, itt nem állítható; az idő és a szint igen", async () => {
    resetMeasure("response");
    act(() => root.render(<SpectrogramView xRange={[20, 500]} />));
    expect(lastReq()).toMatchObject({ f_min: 20, f_max: 500 });
    deliver(SPEC);
    expect(q("spec-band-low")).toBeNull();
    await act(async () => q("room-spectrum-time-range")!.click());
    expect(["x", "y", "t"].map((a) => q(`room-spectrum-time-range-${a}`) !== null)).toEqual([false, true, true]);
    expect(q("room-spectrum-time-range-bass")).toBeNull();
    act(() => root.render(<SpectrogramView xRange={[40, 160]} />));
    await settle();
    expect(lastReq().kind).toBe("resonances");
    deliver(RES);
    await settle();
    expect(lastReq()).toMatchObject({ kind: "spectrogram", f_min: 40, f_max: 160 });
  });

  it("a saját tartomány nem keveredik a közössel: a beállított frekvencia a közös tengelyen nem számít, de megmarad", () => {
    const own = spectrogramAxes();
    const saved = withAxisRange(own, withAxisRange(own, undefined, "x", [10, 200]), "t", [0, 600]);
    const shared = resolveChartView(spectrogramAxes([20, 500]), saved);
    expect([shared.x, shared.t]).toEqual([[20, 500], [0, 600]]);
    expect(axisLimits(spectrogramAxes([20, 500]), "x")).toBeNull();
    expect(resolveChartView(own, saved).x).toEqual([10, 200]);
  });

  it("akadály: kapcsolat és impulzusválasz nélkül a nézet maga mondja meg, mi hiányzik; képesség nélkül nem rajzol", () => {
    resetMeasure("response");
    useToolsStore.setState((prev) => ({ room: { ...prev.room, points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: false }] } }));
    act(() => root.render(<SpectrogramView />));
    expect(q("room-spectrum-time-state")?.getAttribute("data-state")).toBe("blocked");
    expect(reqs()).toHaveLength(0);
    act(() => useDspStore.setState({ caps: ["library", "room_analysis"] }));
    expect(q("spectrogram-view")).toBeNull();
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
    const l = heatColors("multi", { bg: "#000000" }, 64);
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

  it("„Tea”: minden témán egy irányba változó világosság, a halk rész van a háttérhez közel; barna marad, színtévesztéssel is olvasható", () => {
    const css = fs.readFileSync(path.resolve(__dirname, "../src/styles/tokens.css"), "utf8");
    const bgs = [...css.matchAll(/data-theme="[a-z]+-(dark|light)"\][^}]*?--surface-0:\s*(#[0-9a-f]{6})/gi)].map((m) => [m[1]!, m[2]!] as const);
    expect(bgs.length).toBeGreaterThanOrEqual(18);
    for (const [mode, bg] of bgs) {
      const l = heatColors("tea", { bg }, 64);
      const stops = TEA_STOPS[mode as "dark" | "light"];
      expect([l[0], l[63]], bg).toEqual([stops[0], stops[8]]);
      const dir = mode === "dark" ? 1 : -1;
      const y = l.map(lum);
      for (let i = 1; i < 64; i++) expect(dir * (y[i]! - y[i - 1]!), `${bg} ${i}`).toBeGreaterThan(0.3);
      expect(dir * (y[63]! - y[0]!), bg).toBeGreaterThan(80);
      expect(Math.abs(y[0]! - lum(bg)), bg).toBeLessThan(10);
      const blind = l.map((h) => lum(cvd(h, [[0.29275, 0.70725, 0], [0.29275, 0.70725, 0], [-0.02234, 0.02234, 1]])));
      for (let i = 1; i < 64; i++) expect(dir * (blind[i]! - blind[i - 1]!), `${bg} zöldhiány ${i}`).toBeGreaterThan(-0.1);
      // egyetlen meleg árnyalat: mindig vörös ≥ zöld ≥ kék
      for (const h of l) {
        const [r, g, b] = [1, 3, 5].map((i) => parseInt(h.slice(i, i + 2), 16)) as [number, number, number];
        expect(r >= g && g >= b, h).toBe(true);
      }
    }
  });

  it("több szín: a szomszédos állomások jól elkülönülnek", () => {
    const rgb = HEAT_STOPS.map((h) => [1, 3, 5].map((i) => parseInt(h.slice(i, i + 2), 16)));
    for (let i = 1; i < rgb.length; i++) expect(Math.hypot(...rgb[i]!.map((v, k) => v - rgb[i - 1]![k]!)), HEAT_STOPS[i]).toBeGreaterThan(35);
  });

  it("a szint helye a skálán: 0 dB a teteje, −60 dB és alatta az alja", () => {
    expect([0, -30, -60, -120, 5].map((v) => heatPosition(v))).toEqual([1, 0.5, 0, 0, 1]);
  });

  it("alapból „Tea”; a választó mindkét skálát adja, felirattal", () => {
    open();
    expect(q("heat-scale-tea")?.getAttribute("aria-pressed")).toBe("true");
    expect([q("heat-scale-tea")?.textContent, q("heat-scale-multi")?.textContent]).toEqual(["Tea", "Színes"]);
    click(q("heat-scale-multi"));
    expect(useMeasureStore.getState().heatScale).toBe("multi");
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

describe("Rajz", () => {
  type Op = { op: string; args: number[]; text?: string; dash: number[]; stroke: string };
  /** Felvevő vászon: a hívások az akkori vonalmintával és színnel; szövegszélesség: 6 képpont betűnként. */
  const recorder = () => {
    const ops: Op[] = [];
    const st: Record<string, unknown> = { dash: [] as number[], strokeStyle: "" };
    const stack: Array<Record<string, unknown>> = [];
    const ctx = new Proxy(st, {
      get: (_o, k: string) => {
        if (k === "measureText") return (x: string) => ({ width: x.length * 6 });
        if (k === "save") return () => void stack.push({ ...st });
        if (k === "restore") return () => void Object.assign(st, stack.pop());
        if (k === "setLineDash") return (d: number[]) => void (st.dash = d);
        if (k in st) return st[k];
        return (...a: unknown[]) =>
          void ops.push({ op: k, args: a.filter((v) => typeof v === "number") as number[], text: a.find((v) => typeof v === "string") as string, dash: st.dash as number[], stroke: String(st.strokeStyle) });
      },
      set: (o, k: string, v) => ((o[k] = v), true),
    });
    return { ops, ctx: ctx as unknown as CanvasRenderingContext2D };
  };
  const C = { bg: "#e9e3da", grid: "#aaaaaa", text: "#555555", strong: "#1e1915", mark: "#000000", series: ["#2059d0"], tokens: {}, ui: { "--ink-muted": "#666666" } };
  const paint = (marks: Array<{ hz: number; text: string; noise: boolean }>) => {
    const r = recorder();
    const L = paintSpectrogram(r.ctx, SPEC, 900, 400, C, { marks, scale: "tea", peaks: null, t: (k) => k });
    return { L, ops: r.ops };
  };

  it("zengő hang: szaggatott függőleges vonal a kép aljáig, a tetején a frekvenciája; az állandó zajhoz nem jár ilyen vonal", () => {
    const { L, ops } = paint([
      { hz: 50, text: "50 Hz · brumm", noise: true },
      { hz: 47, text: "47 Hz", noise: false },
    ]);
    const low = L.plot.t + L.plot.h;
    const at = (hz: number) => ops.filter((o) => o.op === "lineTo" && Math.abs(o.args[0]! - L.posF(hz)) < 1 && o.dash.length > 0 && Math.abs(o.args[1]! - low) < 0.01);
    expect(at(47).map((o) => o.stroke)).toEqual([C.strong, C.bg]);
    expect(at(50)).toHaveLength(0);
    const label = ops.find((o) => o.op === "fillText" && o.text === "47 Hz")!;
    expect(label.args[1]!).toBeGreaterThan(L.plot.t);
    expect(label.args[1]!).toBeLessThan(L.plot.t + 25);
    expect(ops.some((o) => o.op === "fillText" && o.text === "50 Hz · brumm")).toBe(true);
  });

  it("a feliratok nem takarják egymást, a szakaszok nevét sem; a vonalak után kerülnek a képre", () => {
    const hz = [30, 37, 44, 47, 50, 68, 100, 124, 128, 300, 420, 470];
    const { L, ops } = paint(hz.map((v) => ({ hz: v, text: `${v} Hz`, noise: false })));
    const boxes = ops.filter((o) => o.op === "roundRect").map((o) => o.args);
    expect(boxes.length).toBeGreaterThan(hz.length - 2);
    boxes.forEach((a, i) =>
      boxes.slice(i + 1).forEach((b) => {
        const overlap = a[0]! < b[0]! + b[2]! && b[0]! < a[0]! + a[2]! && a[1]! < b[1]! + b[3]! && b[1]! < a[1]! + a[3]!;
        expect(overlap, `${a} | ${b}`).toBe(false);
      })
    );
    for (const b of boxes) expect(b[0]! >= L.plot.l - 1 && b[0]! + b[2]! <= L.plot.l + L.plot.w + 1, `${b}`).toBe(true);
    const lastDash = ops.reduce((k, o, i) => (o.op === "lineTo" && o.dash.length > 0 ? i : k), -1);
    expect(ops.findIndex((o) => o.op === "roundRect")).toBeGreaterThan(lastDash);
  });

  it("a képen a zengő hang csak szám, az állandó zaj szóval is; a vonal jelentése a kép alatt áll", () => {
    open();
    deliver(SPEC);
    expect(q("room-spectrum-time-mode-key")).toBeNull();
    deliver(RES);
    expect(q("room-spectrum-time-mode-key")?.textContent).toBe("zengő hang");
  });
});

describe("A kép tengelyei", () => {
  it("balról jobbra a frekvencia, felülről lefelé az idő; a mérés előtti csend legfelül", () => {
    const L = layoutOf(SPEC, 1000, 500);
    expect(L.posF(20)).toBeCloseTo(L.plot.l, 0);
    expect(L.posF(SPEC.f[SPEC.f.length - 1]!)).toBeCloseTo(L.plot.l + L.plot.w, 0);
    expect(L.posT(400)).toBeGreaterThan(L.posT(0));
    expect(L.posT(SPEC.t_ms[SPEC.t_ms.length - 1]!)).toBeCloseTo(L.plot.t + L.plot.h, 6);
    expect(L.silence!.y + L.silence!.h).toBeLessThanOrEqual(L.plot.t);
    expect(L.cellAt(L.plot.l + 5, L.silence!.y + 5).ti).toBe(-1);
  });

  it("a „Zaj vagy zengés” kisebb képe ugyanígy áll: ugyanaz a billentyű ugyanoda lép, ugyanabban a sorrendben mondja", () => {
    const step = (view: "noise" | "spectrogram", id: string) => {
      resetMeasure(view);
      renderMeasure(root);
      deliver(view === "noise" ? RES : SPEC);
      deliver(view === "noise" ? SPEC : RES);
      const press = (k: string) => act(() => void q(`${id}-wrap`)!.dispatchEvent(new KeyboardEvent("keydown", { key: k, bubbles: true, cancelable: true })));
      const out: string[] = [];
      for (const k of ["Home", "ArrowRight", "ArrowUp", "End", "ArrowDown"]) {
        press(k);
        out.push(`${k}: ${q(`${id}-wrap`)!.getAttribute("data-cell")} ${q(`${id}-cursor`)!.textContent!.split(" · ").slice(0, 3).join(" · ")}`);
      }
      return { out, label: q(`${id}-wrap`)!.getAttribute("aria-label") };
    };
    const small = step("noise", "room-spectrogram");
    act(() => root.unmount());
    root = createRoot(container);
    useToolsStore.setState((prev) => ({ room: { ...prev.room, analysis: {} } }));
    const large = step("spectrogram", "room-spectrum-time");
    expect(small).toEqual(large);
    expect(small.out[0]).toMatch(/^Home: \d+,0 20 Hz · /);
  });

  it("a bal és a jobb margó a közös grafikoné: azonos tartománnyal a frekvenciák a fölötte álló görbe alá esnek", () => {
    for (const w of [640, 1180]) {
      const L = layoutOf(SPEC, w, 300);
      const [f0, f1] = [SPEC.f[0]!, SPEC.f[SPEC.f.length - 1]!];
      // a `MeasureChart` leképezése (xyPainter)
      const xOf = (f: number) => PAD.l + (Math.log10(f / f0) / Math.log10(f1 / f0)) * (w - PAD.l - PAD.r);
      for (const f of [f0, 47, 128, f1]) expect(L.posF(f), `${w} ${f}`).toBeCloseTo(xOf(f), 6);
    }
  });

  it("a cella közepe és a mutató helye ugyanazt a cellát adja", () => {
    const L = layoutOf(SPEC, 900, 420);
    for (const c of [{ ti: 0, fi: 0 }, { ti: 40, fi: 77 }, { ti: SPEC.t_ms.length - 1, fi: SPEC.f.length - 1 }, { ti: -1, fi: 30 }]) {
      expect(L.cellAt(...L.center(c)), JSON.stringify(c)).toEqual(c);
    }
  });

  it("a nyilak a képen látható irányba lépnek", () => {
    const c = { ti: 20, fi: 30 };
    expect(stepCell(SPEC, c, "ArrowRight", false)).toEqual({ ti: 20, fi: 31 });
    expect(stepCell(SPEC, c, "ArrowDown", true)).toEqual({ ti: 30, fi: 30 });
    expect(stepCell(SPEC, { ti: 0, fi: 3 }, "ArrowUp", false)).toEqual({ ti: -1, fi: 3 });
    expect(stepCell(SPEC, c, "End", false)).toEqual({ ti: 20, fi: SPEC.f.length - 1 });
    open();
    deliver(SPEC);
    key("Home");
    expect(cursor()).toMatch(/^20 Hz · /);
    for (let i = 0; i < 20; i++) key("ArrowUp", true);
    expect(cursor()).toContain("Csend a mérés előtt");
  });

  it("20 Hz alatt a csendnek nincs mért szintje: „nem dönthető el”", () => {
    const low = { ...SPEC, f: SPEC.f.map((_, i) => 10 * 20 ** (i / (SPEC.f.length - 1))) };
    const c = cleanSpectrogram(low);
    low.f.forEach((f, i) => expect(c.noise_db![i] === null, `${f}`).toBe(f < 19.9));
    expect(cleanSpectrogram(SPEC).noise_db).toEqual(SPEC.noise_db);
  });
});
