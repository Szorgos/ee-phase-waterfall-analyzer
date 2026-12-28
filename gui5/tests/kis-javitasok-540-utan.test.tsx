/**
 * Kisebb javítások az 5.4.0 után (a T1 próbája: src/store/audioOptsEcho.test.ts):
 * - A7: a Convolver színpadának nézete a látható görbékhez igazodik; kézzel nagyítható, tolható, a határok beírhatók.
 * - C: a megnyitott album szóló száma ki van emelve; a Hangzás vízesése elhagyáskor elengedi a WebGL-kapcsolatot.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sent: ClientMessage[] = [];
vi.mock("@/ws/session", async (orig) => ({
  ...(await orig<typeof import("@/ws/session")>()),
  sendEngineMessage: (msg: ClientMessage) => {
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
}));

import { useChartPrefs } from "@/components/chart/chartPrefs";
import { CONV_CHART_ID, convPan, convStageView, convZoom, type ConvCurvesInput } from "@/dsp/convolverView";
import type { EqTargetOverlayResult } from "@/dsp/eqTargetOverlay";
import { makeLogGrid } from "@/dsp/headphoneTarget";
import { irPreview, type DecodedIr } from "@/dsp/irBinary";
import { useAppStore } from "@/store/appStore";
import { holdIrForProfile, useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import { useToolsStore } from "@/store/toolsStore";
import { AlbumsPane } from "@/views/library/AlbumsPane";
import { ConvolverStage } from "@/views/sound/ConvolverStage";
import { WaterfallCanvas } from "@/views/sound/WaterfallCanvas";

let container: HTMLDivElement;
let root: Root;
const q = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const click = (el: HTMLElement | null) => act(() => el!.click());
const INITIAL_DSP = useDspStore.getState();
const INITIAL_TOOLS = useToolsStore.getState();
const INITIAL_PLAYER = usePlayerStore.getState();

beforeAll(() => {
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8"), sandbox);
  (window as unknown as { AQ_I18N: unknown }).AQ_I18N = sandbox.window.AQ_I18N;
  class RO {
    observe() {}
    disconnect() {}
    unobserve() {}
  }
  (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = RO;
});

beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  useDspStore.setState(INITIAL_DSP, true);
  useToolsStore.setState(INITIAL_TOOLS, true);
  usePlayerStore.setState(INITIAL_PLAYER, true);
  useChartPrefs.setState({ zoom: {} });
  act(() => useTargetOverlayStore.getState().resetForTests());
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "sound", sampleRate: 48000 });
  useDspStore.setState({ hasEngineState: true });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  holdIrForProfile(null);
});

describe("A7: a Convolver nézete", () => {
  const freq = makeLogGrid(20, 20000, 24);
  /** Kitalált mérés: +19 dB-es púp 140 Hz körül, 25 Hz alatt nagy esés. */
  const measured = freq.map((f) => 19 * Math.exp(-Math.pow(Math.log2(f / 140) / 0.3, 2)) - (f < 25 ? 60 : 0));
  const overlay = (mode: "none" | "expected") =>
    ({
      mode,
      bands: mode === "none" ? [] : [{ freq, lo: freq.map(() => -3), center: freq.map(() => 0), hi: freq.map(() => 3) }],
      expected: mode === "none" ? null : { freq, measuredNormDb: measured, expectedDb: measured.map((v) => v / 4) },
    }) as unknown as EqTargetOverlayResult;
  /** Szűrő: 0 dB, 20 Hz alatt −90 dB. */
  const input = (mode: "none" | "expected"): ConvCurvesInput => ({
    filter: (fs) => ({ db: fs.map((f) => (f < 20 ? -90 : 0)) }),
    overlay: overlay(mode),
    freqRange: "1-24k",
    nyquist: 24000,
  });

  it("méréssel: a mért púp teteje is belefér, a mély levágás nem lapítja össze a képet, a vízszintes sáv a mérésé", () => {
    const { view, outOfView } = convStageView(input("expected"), undefined);
    expect(Math.max(...measured)).toBeGreaterThan(18);
    expect(view.y[1]).toBe(20);
    expect(view.y[0]).toBe(-25); // legfeljebb 45 dB a legfelső pont alatt
    expect(view.x![0]).toBeCloseTo(20, 6);
    expect(view.x![1]).toBeCloseTo(20000, 3);
    expect(view.zoomed).toBe(false);
    expect(outOfView).toBe(false);
  });

  it("mérés nélkül az Equalizer tartománya; a 20 Hz alatti levágás a skála alját nem húzza le", () => {
    const { view } = convStageView(input("none"), undefined);
    expect(view.x).toEqual([1, 24000]);
    expect(view.y).toEqual([-5, 5]);
  });

  it("nagyítás és eltolás: a mutató alatti pont helyben marad, a határokon túl nem megy; a másik tengely automata marad", () => {
    const auto = convStageView(input("expected"), undefined);
    const z = convZoom(undefined, auto.view, "x", 0, 2);
    const near = convStageView(input("expected"), z);
    expect(near.view.x![0]).toBeCloseTo(20, 6);
    expect(near.view.x![1]).toBeCloseTo(Math.sqrt(20 * 20000), 3);
    expect(near.view.ySet).toBe(false);
    expect(near.view.y[1]).toBe(20);

    let far = z;
    for (let i = 0; i < 60; i++) far = convPan(far, convStageView(input("expected"), far).view, "x", -0.5);
    expect(convStageView(input("expected"), far).view.x![0]).toBeCloseTo(1, 6);
    for (let i = 0; i < 60; i++) far = convZoom(far, convStageView(input("expected"), far).view, "x", 0.5, 1 / 1.5);
    expect(convStageView(input("expected"), far).view.x).toEqual([1, 24000]);

    const y = convStageView(input("expected"), convPan(undefined, auto.view, "y", -1));
    expect(y.view.y).toEqual([-70, -25]);
    expect(y.outOfView).toBe(true);
  });

  const roomResult = (): MeasurementResultMessage => ({
    type: "measurement_result",
    channel: "both",
    snr_db: 42,
    peak_db: -8,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 38,
    point_count: 1,
    points: [],
    freqs: freq,
    measured_dbs: measured.map((v) => 75 + v),
    target_dbs: freq.map(() => 0),
    bands: [],
  });
  const renderStage = (withMeasurement: boolean) => {
    const a = new Float32Array(32768);
    a[12000] = 0.5;
    const ir: DecodedIr = { name: "szoba.wav", sr: 48000, channels: [a, a], frames: a.length };
    holdIrForProfile(ir);
    act(() => {
      useDspStore.setState({
        modules: { ...useDspStore.getState().modules, eq: false, convolver: true },
        ir: { name: ir.name, sr: ir.sr, channels: 2, frames: ir.frames, preview: irPreview(ir, 400) } as never,
      });
      if (withMeasurement) {
        useToolsStore.getState().loadSavedMeasurement(roomResult());
        useTargetOverlayStore.getState().setSlotTarget(0, "builtin:room_flat");
      }
      root.render(<ConvolverStage />);
    });
  };
  const viewOf = (axis: "x" | "y") => q("conv-curve-canvas")!.getAttribute(`data-view-${axis}`)!.split(" ").map(Number);
  const type = (id: string, text: string) =>
    act(() => {
      const el = q(id) as HTMLInputElement;
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, text);
      el.dispatchEvent(new Event("input", { bubbles: true }));
    });

  it("a felületen: gombos nagyítás, beírt határ, és az „Igazítás” visszaállítja a görbékhez igazított nézetet", () => {
    renderStage(true);
    const x0 = viewOf("x");
    const y0 = viewOf("y");
    expect(x0).toEqual([20, 20000]);
    expect(q("btn-conv-fit")!.getAttribute("aria-disabled")).toBe("true");
    expect(q("btn-conv-fit")!.textContent).toBe("Igazítás");

    click(q("btn-conv-zoom-in"));
    expect(viewOf("x")[0]).toBeGreaterThan(20);
    expect(viewOf("x")[1]).toBeLessThan(20000);
    click(q("btn-conv-fit"));
    expect(viewOf("x")).toEqual(x0);

    // a Mérés „Tartomány” ablaka ugyanezt a nézetet állítja
    click(q(`${CONV_CHART_ID}-range`));
    type(`${CONV_CHART_ID}-range-x-lo`, "100");
    type(`${CONV_CHART_ID}-range-x-hi`, "200");
    type(`${CONV_CHART_ID}-range-y-hi`, "30");
    expect(viewOf("x")).toEqual([100, 200]);
    expect(viewOf("y")[1]).toBe(30);
    type(`${CONV_CHART_ID}-range-x-lo`, "0");
    expect(q(`${CONV_CHART_ID}-range-x-error`)!.textContent).not.toBe("");
    expect(viewOf("x")).toEqual([100, 200]);
    click(q("btn-conv-fit"));
    expect(viewOf("x")).toEqual(x0);
    expect(viewOf("y")).toEqual(y0);
  });

  it("a beírt tartomány akkor is megmarad, ha a görbék (és velük az automatikus tartomány) közben változnak", () => {
    renderStage(false);
    click(q(`${CONV_CHART_ID}-range`));
    type(`${CONV_CHART_ID}-range-x-lo`, "5");
    type(`${CONV_CHART_ID}-range-x-hi`, "100");
    act(() => {
      useToolsStore.getState().loadSavedMeasurement(roomResult());
      useTargetOverlayStore.getState().setSlotTarget(0, "builtin:room_flat");
    });
    expect(viewOf("x")).toEqual([5, 100]);
  });

  it("a Convolver görgője és a Home nem írja át az Equalizer nézetét", () => {
    renderStage(true);
    const eq = () => {
      const s = useDspStore.getState();
      return [s.eqZoomX, s.eqPanCenterU, s.eqDbRange, s.eqDbCenter, s.eqAutoFit];
    };
    act(() => useDspStore.setState({ eqZoomX: 3, eqPanCenterU: 0.4, eqAutoFit: false }));
    const before = eq();
    const canvas = q("conv-curve-canvas")!;
    const x0 = viewOf("x");
    act(() => {
      canvas.dispatchEvent(new WheelEvent("wheel", { deltaY: -100, ctrlKey: true, bubbles: true, cancelable: true }));
    });
    expect(viewOf("x")).not.toEqual(x0);
    act(() => {
      canvas.dispatchEvent(new KeyboardEvent("keydown", { key: "Home", bubbles: true }));
    });
    expect(viewOf("x")).toEqual(x0);
    expect(eq()).toEqual(before);
  });
});

describe("C: apró javítások", () => {
  it("a megnyitott album szóló száma ki van emelve; más forrásnál nincs kiemelés", () => {
    act(() => {
      usePlayerStore.setState({
        albums: [{ id: "a1", title: "Tizenegy lépés" }],
        albumsTotal: 1,
        currentAlbum: { id: "a1", title: "Tizenegy lépés", artist: "Kitalált Trió", tracks: [{ id: "t1", title: "Egy" }, { id: "t2", title: "Kettő" }] },
        media: { ...INITIAL_PLAYER.media, available: true },
        queueItems: [{ id: "t2", title: "Kettő" }],
        queueIndex: 0,
      } as never);
      root.render(<AlbumsPane />);
    });
    const playing = () => [...document.querySelectorAll('.aq-zt-szam[data-playing="true"]')].map((e) => e.textContent);
    expect(playing()).toHaveLength(1);
    expect(playing()[0]).toContain("Kettő");
    act(() => usePlayerStore.setState({ media: { ...INITIAL_PLAYER.media, available: false } }));
    expect(playing()).toEqual([]);
  });

  it("a vízesés elhagyáskor felszabadítja és elengedi a WebGL-kapcsolatot", () => {
    const calls: string[] = [];
    // Kitalált three.js: minden tagja hívható és példányosítható, csak a rajzoló figyelt
    const any: unknown = new Proxy(function () {}, {
      get: (_t, k) => (k === Symbol.toPrimitive ? () => 0 : any),
      construct: () => any as object,
      apply: () => any,
      set: () => true,
    });
    class WebGLRenderer {
      setSize() {}
      setPixelRatio() {}
      getPixelRatio = () => 1;
      render() {}
      dispose = () => void calls.push("dispose");
      forceContextLoss = () => void calls.push("forceContextLoss");
    }
    const w = window as unknown as { THREE?: unknown };
    w.THREE = new Proxy({ WebGLRenderer } as Record<string, unknown>, { get: (t, k) => t[k as string] ?? any });
    try {
      act(() => root.render(<WaterfallCanvas />));
      expect(calls).toEqual([]);
      act(() => root.render(<div />));
      expect(calls).toEqual(["dispose", "forceContextLoss"]);
    } finally {
      delete w.THREE;
    }
  });
});