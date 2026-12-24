import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { EqBandPayload, EqResponseMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sentMessages: Array<{ type: string; [k: string]: unknown }> = [];

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: { type: string }) => {
    sentMessages.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  subscribeSpectrum: () => () => {},
  subscribeEqResponse: () => () => {},
  getLastSpectrum: () => null,
  getLastEqResponse: () => null,
}));

import { eqCurveExtent, fitDbView, isCurveOutOfView, visibleUBounds } from "@/dsp/eqView";
import { makeFreqAxis, STORAGE_EQ_FREQ_RANGE } from "@/dsp/freqAxis";
import { applyImportedConfig, type NormalizedImportResult } from "@/dsp/importApply";
import type { PresetsDoc } from "@/dsp/presets";
import { useAppStore } from "@/store/appStore";
import { STORAGE_BAND_LABELS_EQ, useDspStore } from "@/store/dspStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import { buildSoundViewSlots } from "@/views/SoundView";

const bell = (freq: number, gain: number, q = 1): EqBandPayload => ({
  type: 1,
  mode: 0,
  slope: 0,
  freq,
  gain,
  q,
  width: 4,
});

function mockCanvasBox(canvas: HTMLCanvasElement, width = 800, height = 360) {
  vi.spyOn(canvas, "getBoundingClientRect").mockReturnValue({
    x: 0,
    y: 0,
    left: 0,
    top: 0,
    right: width,
    bottom: height,
    width,
    height,
    toJSON: () => ({}),
  } as DOMRect);
  const ctx = {
    setTransform: vi.fn(),
    fillRect: vi.fn(),
    clearRect: vi.fn(),
    beginPath: vi.fn(),
    moveTo: vi.fn(),
    lineTo: vi.fn(),
    closePath: vi.fn(),
    stroke: vi.fn(),
    fill: vi.fn(),
    arc: vi.fn(),
    rect: vi.fn(),
    clip: vi.fn(),
    save: vi.fn(),
    restore: vi.fn(),
    setLineDash: vi.fn(),
    fillText: vi.fn(),
    measureText: (txt: string) => ({ width: txt.length * 6 }),
    createLinearGradient: () => ({ addColorStop: vi.fn() }),
  };
  vi.spyOn(canvas, "getContext").mockReturnValue(ctx as unknown as CanvasRenderingContext2D);
}

let container: HTMLDivElement;
let root: Root;

function renderNode(node: ReactNode): void {
  act(() => {
    root.render(node);
  });
}

function byTestId<T extends HTMLElement = HTMLElement>(id: string): T {
  // a fejléc két menüjének tartalma a dokumentum törzsébe kerül (Popover), ezért ott is keresünk
  const el = container.querySelector<T>(`[data-testid="${id}"]`) ?? document.querySelector<T>(`[data-testid="${id}"]`);
  if (!el) throw new Error(`Nem található elem: data-testid="${id}"`);
  return el;
}

function queryTestId<T extends HTMLElement = HTMLElement>(id: string): T | null {
  return container.querySelector<T>(`[data-testid="${id}"]`);
}

function clickEl(el: HTMLElement): void {
  act(() => {
    el.click();
  });
}

function changeSelect(el: HTMLSelectElement, value: string): void {
  act(() => {
    const setter = Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, "value")?.set;
    setter?.call(el, value);
    el.dispatchEvent(new Event("change", { bubbles: true }));
  });
}

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

beforeEach(() => {
  localStorage.clear();
  sentMessages.length = 0;
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);

  useAppStore.setState({ connectionPhase: "connected", lang: "hu", sampleRate: 48000 });
  useInspectorDockStore.setState({ dock: "end", isDrawer: false });
  useDspStore.setState({
    hasEngineState: true,
    modules: { ...useDspStore.getState().modules, eq: true, convolver: false, limiter: false },
    bands: [bell(100, 4), bell(1000, -3)],
    bandsR: [bell(100, 4), bell(1000, -3)],
    eqSplit: false,
    eqActiveChannel: "L",
    preamp: -4.5,
    preampOrigin: "auto",
    selectedModule: "eq",
    stageMode: "curve",
    selectedBandIndex: 0,
    showEqCurve: true,
    showDelay: false,
    showPhase: false,
    eqDbRange: 12,
    eqDbCenter: 0,
    eqAutoFit: true,
    eqFitAttn: false,
    eqDraggingBand: false,
    eqZoomX: 1,
    eqPanCenterU: 0.5,
    eqFreqRange: "1-24k",
    showBandLabelsEq: true,
    eqExpanded: false,
    compareCurves: [],
    compareDiffMode: false,
    compareDiffTargetId: null,
    presetsDoc: {
      version: 1,
      active: "Alap",
      presets: {
        Alap: { kind: "manual", bands: [bell(100, 4)], preamp: -4.5, eqMode: 0 },
        Melyes: { kind: "manual", bands: [bell(60, 12, 0.7)], preamp: -12.5, eqMode: 0 },
        Magas: { kind: "manual", bands: [bell(8000, 6, 1)], preamp: -6.5, eqMode: 0 },
        Harmadik: { kind: "manual", bands: [bell(500, -5, 1)], preamp: 0, eqMode: 0 },
      },
    } as PresetsDoc,
  });
});

afterEach(() => {
  act(() => {
    root.unmount();
  });
  container.remove();
  vi.restoreAllMocks();
});

describe("J1 – automatikus skálaigazítás, önjavítás, data-attn és sávhúzás alatti tiltás", () => {
  it("kiváltó események: első állapot, profilválasztás, csatorna- és split-váltás, eq_response, import", async () => {
    // 1. Első állapot átvétele
    useDspStore.setState({ hasEngineState: false, eqDbRange: 6, eqDbCenter: 0, eqAutoFit: true });
    useDspStore.getState().ingestServerMessage({
      type: "state",
      reason: "full",
      bands: [bell(80, 18, 0.7)],
      preamp: -18.5,
      modules: { eq: 1 },
    } as never);
    expect(useDspStore.getState().eqDbRange).toBeGreaterThan(6);

    // 2. Profilválasztás
    useDspStore.setState({ eqDbRange: 3, eqDbCenter: 0, eqAutoFit: true });
    useDspStore.getState().selectPreset("Melyes");
    expect(useDspStore.getState().eqDbRange).toBeGreaterThan(6);

    // 3. Külön B/J (setEqSplit) és csatornaváltás (Bal/Jobb)
    useDspStore.setState({
      eqSplit: false,
      bands: [bell(100, 2)],
      bandsR: [bell(100, 16)],
      preamp: -16.5,
      eqDbRange: 3,
      eqAutoFit: true,
    });
    useDspStore.getState().setEqSplit(true);
    expect(useDspStore.getState().eqDbRange).toBeGreaterThan(8);
    expect(useDspStore.getState().eqDbCenter).toBeLessThan(-4);

    useDspStore.setState({ eqDbRange: 3, eqDbCenter: 0, eqAutoFit: true });
    useDspStore.getState().setEqActiveChannel("R");
    expect(useDspStore.getState().eqDbRange).toBeGreaterThan(8);

    // 4. eq_response megérkezése (pl. EQ mód váltás után)
    useDspStore.setState({
      eqSplit: false,
      eqMode: 1,
      bands: [bell(100, 3)],
      preamp: -3.5,
      eqDbRange: 3,
      eqAutoFit: true,
    });
    const resp: EqResponseMessage = {
      type: "eq_response",
      mode: 1,
      sr: 48000,
      freq: [20, 100, 1000, 20000],
      mag: [0, 18, 0, -4],
    };
    useDspStore.getState().onEqResponse(resp);
    expect(useDspStore.getState().eqDbRange).toBeGreaterThan(8);

    // 5. Import alkalmazása
    useDspStore.setState({ eqDbRange: 3, eqAutoFit: true });
    const imp: NormalizedImportResult = {
      preamp: -15,
      bandsL: [bell(60, 14, 0.8)],
      bandsR: [],
      eqSplit: false,
      delayLMs: 0,
      delayRMs: 0,
      convL: null,
      convR: null,
      skipped: [],
      format: "APO Parametric EQ",
    };
    await applyImportedConfig(imp, { resetOtherModules: false, kind: "autoeq", presetName: "ImpTest" });
    expect(useDspStore.getState().eqDbRange).toBeGreaterThan(10);
  });

  it("önjavítás: kilógó görbénél Auto BE igazít, Auto KI esetén data-attn megjelenik, sávhúzás alatt nem igazít", () => {
    const rafQueue: FrameRequestCallback[] = [];
    vi.spyOn(window, "requestAnimationFrame").mockImplementation((cb) => {
      rafQueue.push(cb);
      return rafQueue.length;
    });
    vi.spyOn(window, "cancelAnimationFrame").mockImplementation(() => {});

    // Sávhúzás közben nem igazít
    useDspStore.setState({
      bands: [bell(100, 20, 0.7)],
      preamp: -20.5,
      eqDbRange: 3,
      eqDbCenter: 0,
      eqAutoFit: true,
      eqDraggingBand: true,
    });
    renderNode(buildSoundViewSlots().stage);
    const canvas = byTestId<HTMLCanvasElement>("eq-spectrum-canvas");
    mockCanvasBox(canvas);

    act(() => {
      while (rafQueue.length > 0) rafQueue.shift()!(16);
    });
    expect(useDspStore.getState().eqDbRange).toBe(3);

    // Húzás elengedése után igazít
    act(() => {
      useDspStore.getState().setEqDraggingBand(false);
    });
    expect(useDspStore.getState().eqDbRange).toBeGreaterThan(10);

    // Auto KI + kilógó görbe → data-attn="true" a btn-eq-fit-y gombon
    act(() => {
      useDspStore.setState({ eqAutoFit: false, eqDbRange: 3, eqDbCenter: 0, eqFitAttn: false });
    });
    renderNode(buildSoundViewSlots().stage);
    act(() => {
      while (rafQueue.length > 0) rafQueue.shift()!(32);
    });
    expect(useDspStore.getState().eqFitAttn).toBe(true);
    const fitBtn = byTestId("btn-eq-fit-y");
    expect(fitBtn.getAttribute("data-attn")).toBe("true");
    expect(fitBtn.getAttribute("title")).toContain("kilóg");
  });

  it("önjavítás határon klampolt görbére (48 dB / ±36 dB): a hívások száma korlátos, nem végtelen ciklus", () => {
    const rafQueue: FrameRequestCallback[] = [];
    vi.spyOn(window, "requestAnimationFrame").mockImplementation((cb) => {
      rafQueue.push(cb);
      return rafQueue.length;
    });
    vi.spyOn(window, "cancelAnimationFrame").mockImplementation(() => {});

    // Extrém görbe, amely a 48 dB / ±36 dB korláton túlnyúlik
    useDspStore.setState({
      bands: [bell(100, 36, 0.5), bell(110, 36, 0.5), bell(120, 36, 0.5), bell(500, -36, 0.5)],
      preamp: -36,
      eqDbRange: 48,
      eqDbCenter: 0,
      eqAutoFit: true,
    });
    const fitSpy = vi.spyOn(useDspStore.getState(), "fitEqView");

    renderNode(buildSoundViewSlots().stage);
    const canvas = byTestId<HTMLCanvasElement>("eq-spectrum-canvas");
    mockCanvasBox(canvas);

    let steps = 0;
    act(() => {
      while (rafQueue.length > 0 && steps < 25) {
        rafQueue.shift()!(steps * 16);
        steps++;
      }
    });
    expect(steps).toBeLessThan(10);
    expect(fitSpy.mock.calls.length).toBeLessThanOrEqual(2);
    expect(isCurveOutOfView(-70, 70, 48, 0)).toBe(true);
    expect(fitDbView(-70, 70).range).toBe(48);
  });
});

describe("J2 – tartományváltó, 8× nagyítás, Home, szélső jelölő, dupla kattintás 10–24k, sávcímke-csík", () => {
  it("8× a felső nagyítási határ, Home a választott tartományra áll vissza, tartományváltás nullázza a zoomot", () => {
    renderNode(buildSoundViewSlots().stage);
    const slider = byTestId<HTMLInputElement>("slider-eq-zoom");
    expect(slider.max).toBe("8");

    act(() => {
      useDspStore.getState().setEqGraphOption({ eqZoomX: 12, eqPanCenterU: 0.25 });
    });
    expect(useDspStore.getState().eqZoomX).toBe(8);

    // Home billentyű visszaáll az aktív tartomány teljes nézetére
    act(() => {
      useDspStore.getState().setEqFreqRange("0-24k");
      useDspStore.getState().setEqGraphOption({ eqZoomX: 4, eqPanCenterU: 0.7, eqAutoFit: false });
    });
    const canvas = byTestId("eq-spectrum-canvas");
    act(() => {
      canvas.dispatchEvent(new KeyboardEvent("keydown", { key: "Home", bubbles: true }));
    });
    expect(useDspStore.getState().eqFreqRange).toBe("0-24k");
    expect(useDspStore.getState().eqZoomX).toBe(1);
    expect(useDspStore.getState().eqPanCenterU).toBe(0.5);
    expect(useDspStore.getState().eqAutoFit).toBe(true);

    // Tartományváltás visszaállítja a zoomot és elmenti localStorage-ba
    act(() => {
      useDspStore.getState().setEqGraphOption({ eqZoomX: 5, eqPanCenterU: 0.3 });
    });
    changeSelect(byTestId<HTMLSelectElement>("select-eq-freq-range"), "20-20k");
    expect(useDspStore.getState().eqFreqRange).toBe("20-20k");
    expect(useDspStore.getState().eqZoomX).toBe(1);
    expect(useDspStore.getState().eqPanCenterU).toBe(0.5);
    expect(localStorage.getItem(STORAGE_EQ_FREQ_RANGE)).toBe("20-20k");
  });

  it("görgős nagyítás a kurzor alatti frekvenciát helyben tartja", () => {
    renderNode(buildSoundViewSlots().stage);
    const canvas = byTestId<HTMLCanvasElement>("eq-spectrum-canvas");
    mockCanvasBox(canvas, 890, 360); // padL=44, padR=46 → plotW=800

    const clientX = 44 + 800 * 0.25; // xFrac = 0.25
    const axis = makeFreqAxis("1-24k");
    const fBefore = axis.toF(0.25);

    act(() => {
      canvas.dispatchEvent(
        new WheelEvent("wheel", {
          deltaY: -100,
          ctrlKey: true,
          clientX,
          clientY: 180,
          bubbles: true,
          cancelable: true,
        })
      );
    });
    const st = useDspStore.getState();
    expect(st.eqZoomX).toBeGreaterThan(1);
    const { uMin, visSpan } = visibleUBounds(st.eqZoomX, st.eqPanCenterU);
    const fAfter = axis.toF(uMin + 0.25 * visSpan);
    expect(Math.abs(fAfter - fBefore) / fBefore).toBeLessThan(0.02);
  });

  it("tartományon kívüli sáv szélső jelölőt kap és kattintásra kijelölhető", () => {
    useDspStore.setState({
      eqFreqRange: "20-20k",
      bands: [bell(12, 3), bell(1000, -2), bell(22500, 4)],
      selectedBandIndex: 1,
    });
    renderNode(buildSoundViewSlots().stage);

    const leftMarker = byTestId("eq-edge-band-0");
    const rightMarker = byTestId("eq-edge-band-2");
    expect(leftMarker.getAttribute("data-edge-side")).toBe("left");
    expect(rightMarker.getAttribute("data-edge-side")).toBe("right");

    clickEl(rightMarker);
    expect(useDspStore.getState().selectedBandIndex).toBe(2);
  });

  it("dupla kattintással új sáv vehető fel 10 Hz–24 kHz között (20 Hz alatt is)", () => {
    useDspStore.setState({ eqFreqRange: "1-24k", bands: [bell(1000, 0)] });
    renderNode(buildSoundViewSlots().stage);
    const canvas = byTestId<HTMLCanvasElement>("eq-spectrum-canvas");
    mockCanvasBox(canvas, 890, 360); // plotW = 800

    const axis = makeFreqAxis("1-24k");
    const x14 = 44 + axis.toU(14) * 800;
    act(() => {
      canvas.dispatchEvent(
        new MouseEvent("dblclick", { clientX: x14, clientY: 180, bubbles: true, cancelable: true })
      );
    });

    const added = useDspStore.getState().bands[useDspStore.getState().bands.length - 1]!;
    expect(added.freq).toBeGreaterThanOrEqual(10);
    expect(added.freq).toBeLessThan(20);
  });

  it("sávcímke-csík alapból látszik és kapcsolója mentődik localStorage-ba", () => {
    renderNode(buildSoundViewSlots().stage);
    expect(byTestId("eq-band-label-strip")).toBeTruthy();

    const btn = byTestId("btn-eq-band-labels");
    expect(btn.getAttribute("aria-pressed")).toBe("true");
    clickEl(btn);
    expect(useDspStore.getState().showBandLabelsEq).toBe(false);
    expect(localStorage.getItem(STORAGE_BAND_LABELS_EQ)).toBe("0");
    expect(queryTestId("eq-band-label-strip")).toBeNull();
  });

  it("eqCurveExtent a 48 kHz / 44,1 kHz Nyquist-határon túl nem mintavételez", () => {
    const axis = makeFreqAxis("1-24k");
    const ext = eqCurveExtent({
      activeBands: [bell(1000, 6)],
      otherBands: null,
      preamp: 0,
      axis,
      uMin: 0,
      uMax: 1,
      sr: 44100,
    });
    expect(Number.isFinite(ext.lo)).toBe(true);
    expect(Number.isFinite(ext.hi)).toBe(true);
    expect(ext.hi).toBeGreaterThan(5);
  });
});

describe("J3 – profil-összevetés: WS-üzenetet nem küld, max 2 görbe, különbség mód", () => {
  it("mentett profil hozzáadása, láthatóság-kapcsolása, különbség mód és törlés nulla WS-üzenettel", () => {
    renderNode(buildSoundViewSlots().stage);
    expect(byTestId("eq-compare-readonly-note").textContent).toContain("nem szól");

    const select = byTestId<HTMLSelectElement>("select-eq-compare-preset");
    changeSelect(select, "Melyes");
    changeSelect(select, "Magas");

    expect(useDspStore.getState().compareCurves).toHaveLength(2);
    // 3. görbe már nem vehető fel (max 2)
    expect(useDspStore.getState().addComparePreset("Harmadik")).toBe(false);
    expect(select.disabled).toBe(true);

    // Különbség mód és láthatóság-kapcsoló
    clickEl(byTestId("btn-eq-compare-diff"));
    expect(useDspStore.getState().compareDiffMode).toBe(true);
    clickEl(byTestId("btn-eq-compare-toggle-0"));
    expect(useDspStore.getState().compareCurves[0]!.visible).toBe(false);

    // Eltávolítás
    clickEl(byTestId("btn-eq-compare-remove-0"));
    expect(useDspStore.getState().compareCurves).toHaveLength(1);

    // Soha nem küldött WS-üzenetet!
    expect(sentMessages).toEqual([]);
  });
});

describe("Elhelyezés – alsó inspektor oszlopok és 240 px vászonminimum", () => {
  it("alsó helyzetben a Hangzás inspektor az oldalsó részletpanelt használja, és a shell.css 240 px minimumot ír elő", () => {
    useInspectorDockStore.setState({ dock: "bottom", isDrawer: false });
    useDspStore.setState({ selectedModule: "eq", moduleParamsOpen: true });

    renderNode(buildSoundViewSlots().inspector);
    expect(byTestId("dsp-detail-pane")).toBeTruthy();
    expect(byTestId("eq-inspector-panel")).toBeTruthy();

    const shellCss = fs.readFileSync(
      path.resolve(process.cwd(), "src/shell/inspektor/shell.css"),
      "utf8"
    );
    expect(shellCss).toContain("minmax(240px, 1fr)");
    expect(shellCss).toContain("grid-template-columns: repeat(3, minmax(0, 1fr))");
  });
});
