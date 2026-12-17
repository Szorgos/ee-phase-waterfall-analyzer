/**
 * J3: egérgörgős nagyítás a közös `MeasureChart`-on és a Mérés nézetben (valódi komponensekkel).
 * Ellenőrzi: „plain” vs „ctrl” mód és `preventDefault`, kurzor körüli nagyítás, Shift+görgő eltolás,
 * Ctrl+Shift+görgő Y-nagyítás, dupla kattintás és „Teljes nézet” gomb, Home/End kurzormaradás,
 * nézetenkénti megmaradás és tartományszorítás, képexport látható tartománnyal vs teljes szövegexport,
 * telefonos kétujjas csippentés vs egyujjas kurzor, valamint a Mérés nézet asztali/telefonos töréspontja.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (_msg: ClientMessage) => true,
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
  switchToClassicUi: () => {},
}));

const textDownloads: { name: string; content: string }[] = [];
vi.mock("@/dsp/presets", async (orig) => {
  const real = await orig<typeof import("@/dsp/presets")>();
  return { ...real, triggerTextDownload: (name: string, content: string) => textDownloads.push({ name, content }) };
});

import type { ChartSeries } from "@/components/chart/chartModel";
import { readCursorPrefs, useChartPrefs } from "@/components/chart/chartPrefs";
import { MeasureChart, PAD } from "@/components/chart/MeasureChart";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { resetMeasure } from "./measureHarness";

interface Call {
  canvas: HTMLCanvasElement;
  op: string;
  args: unknown[];
}
let calls: Call[] = [];
let imageCanvas: HTMLCanvasElement | null = null;

function fakeContext(canvas: HTMLCanvasElement) {
  const state: Record<string, unknown> = {};
  return new Proxy(state, {
    get(target, prop: string) {
      if (prop in target) return target[prop];
      return (...args: unknown[]) => {
        calls.push({ canvas, op: prop, args });
        return prop === "measureText" ? { width: String(args[0]).length * 6 } : undefined;
      };
    },
  });
}

const texts = (canvas?: HTMLCanvasElement) =>
  calls.filter((c) => c.op === "fillText" && (!canvas || c.canvas === canvas)).map((c) => String(c.args[0]));

const FREQS = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];
const SERIES: ChartSeries[] = [
  { id: "a", label: "1. pont · mért", colorIndex: 0, kind: "measured", x: FREQS, y: FREQS.map((_, i) => i - 5) },
];

const W = 700;
const H = 300;
const q = <E extends Element = HTMLElement>(id: string) =>
  document.querySelector<E & HTMLElement>(`[data-testid="${id}"]`);

function readDomain(id = "c-wrap"): [number, number] {
  const raw = q(id)!.dataset.xDomain!.split(",").map(Number);
  return [raw[0]!, raw[1]!];
}
function readYRange(id = "c-wrap"): [number, number] {
  const raw = q(id)!.dataset.yRange!.split(",").map(Number);
  return [raw[0]!, raw[1]!];
}

function wheel(
  targetId: string,
  opts: { deltaY: number; clientX?: number; clientY?: number; ctrlKey?: boolean; shiftKey?: boolean }
): WheelEvent {
  const ev = new WheelEvent("wheel", {
    deltaY: opts.deltaY,
    clientX: opts.clientX ?? W / 2,
    clientY: opts.clientY ?? H / 2,
    ctrlKey: opts.ctrlKey ?? false,
    shiftKey: opts.shiftKey ?? false,
    bubbles: true,
    cancelable: true,
  });
  act(() => {
    q(targetId)!.dispatchEvent(ev);
  });
  return ev;
}

function pointer(targetId: string, type: string, pointerId: number, clientX: number, clientY = 150, pointerType = "touch") {
  const ev = new MouseEvent(type, { clientX, clientY, bubbles: true, cancelable: true });
  Object.defineProperty(ev, "pointerId", { value: pointerId });
  Object.defineProperty(ev, "pointerType", { value: pointerType });
  act(() => {
    q(targetId)!.dispatchEvent(ev);
  });
}

function mockMedia(phone: boolean) {
  vi.stubGlobal("matchMedia", (query: string) => ({
    matches: phone && query.includes("767"),
    media: query,
    addEventListener() {},
    removeEventListener() {},
  }));
}

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

let host: HTMLDivElement;
let root: Root;

beforeEach(() => {
  calls = [];
  textDownloads.length = 0;
  imageCanvas = null;
  localStorage.clear();
  useChartPrefs.setState({ hidden: {}, table: {}, zoom: {}, cursor: readCursorPrefs() });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_phase"] });
  vi.stubGlobal(
    "ResizeObserver",
    class {
      observe() {}
      disconnect() {}
    }
  );
  mockMedia(false);
  vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (this: HTMLCanvasElement) {
    return fakeContext(this) as unknown as CanvasRenderingContext2D;
  } as unknown as HTMLCanvasElement["getContext"]);
  HTMLCanvasElement.prototype.toBlob = function (cb: BlobCallback, type?: string) {
    imageCanvas = this;
    cb(new Blob(["png"], { type: type ?? "image/png" }));
  };
  vi.spyOn(Element.prototype, "getBoundingClientRect").mockReturnValue({
    x: 0,
    y: 0,
    left: 0,
    top: 0,
    right: W,
    bottom: H,
    width: W,
    height: H,
    toJSON: () => ({}),
  } as DOMRect);
  URL.createObjectURL = () => "blob:j3";
  URL.revokeObjectURL = () => {};
  vi.spyOn(HTMLAnchorElement.prototype, "click").mockImplementation(() => {});
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});

afterEach(async () => {
  await act(async () => root.unmount());
  host.remove();
  vi.restoreAllMocks();
  vi.unstubAllGlobals();
});

const renderChart = (props: Partial<Parameters<typeof MeasureChart>[0]> = {}) =>
  act(() => {
    root.render(
      <MeasureChart
        testId="c"
        label="Próba"
        xAxis={{ kind: "logFreq", title: "Frekvencia (Hz)", domain: [20, 20000] }}
        yAxis={{ title: "Szint (dB)", unit: "dB", range: [-24, 24], ticks: [-24, -12, 0, 12, 24], decimals: 1, signed: true }}
        series={SERIES}
        exportName="aq_j3"
        {...props}
      />
    );
  });

describe("J3: MeasureChart nagyítás (valódi komponens)", () => {
  it("„plain” módban a sima görgő szűkíti a tartományt, elnyeli a görgetést, és a „Teljes nézet” gomb csak nagyítva látszik", () => {
    renderChart({ wheelZoom: "plain" });
    expect(q("c-wrap")!.dataset.zoomed).toBe("false");
    expect(q("c-zoom-reset")).toBeNull();
    expect(readDomain()).toEqual([20, 20000]);

    const ev = wheel("c-wrap", { deltaY: -120 });
    expect(ev.defaultPrevented).toBe(true);
    expect(q("c-wrap")!.dataset.zoomed).toBe("true");
    const [lo, hi] = readDomain();
    expect(lo).toBeGreaterThan(20);
    expect(hi).toBeLessThan(20000);
    expect(q("c-zoom-reset")?.textContent).toBe("Teljes nézet");

    // „Teljes nézet” gomb visszaállít és eltűnik
    act(() => q("c-zoom-reset")!.click());
    expect(q("c-wrap")!.dataset.zoomed).toBe("false");
    expect(readDomain()).toEqual([20, 20000]);
    expect(q("c-zoom-reset")).toBeNull();
  });

  it("„ctrl” módban (alapértelmezés) a sima görgő nem nagyít és nincs preventDefault; a Ctrl+görgő nagyít", () => {
    renderChart();
    const plainEv = wheel("c-wrap", { deltaY: -120 });
    expect(plainEv.defaultPrevented).toBe(false);
    expect(q("c-wrap")!.dataset.zoomed).toBe("false");
    expect(readDomain()).toEqual([20, 20000]);

    const ctrlEv = wheel("c-wrap", { deltaY: -120, ctrlKey: true });
    expect(ctrlEv.defaultPrevented).toBe(true);
    expect(q("c-wrap")!.dataset.zoomed).toBe("true");
    const [lo, hi] = readDomain();
    expect(lo).toBeGreaterThan(20);
    expect(hi).toBeLessThan(20000);
  });

  it("Shift+görgő vízszintesen tol, Ctrl+Shift+görgő Y-tengelyen nagyít, dupla kattintás mindkettőt visszaállítja", () => {
    renderChart({ wheelZoom: "plain" });
    // X-nagyítás
    wheel("c-wrap", { deltaY: -120 });
    wheel("c-wrap", { deltaY: -120 });
    const beforePan = readDomain();

    // Shift+görgő: jobbra tol
    const panEv = wheel("c-wrap", { deltaY: 120, shiftKey: true });
    expect(panEv.defaultPrevented).toBe(true);
    const afterPan = readDomain();
    expect(afterPan[0]).toBeGreaterThan(beforePan[0]);
    expect(afterPan[1]).toBeGreaterThan(beforePan[1]);

    // Ctrl+Shift+görgő: Y-nagyítás
    const yEv = wheel("c-wrap", { deltaY: -120, ctrlKey: true, shiftKey: true });
    expect(yEv.defaultPrevented).toBe(true);
    const [yLo, yHi] = readYRange();
    expect(yLo).toBeGreaterThan(-24);
    expect(yHi).toBeLessThan(24);

    // Dupla kattintás visszaállít teljes nézetre (X és Y is)
    act(() => {
      q("c-wrap")!.dispatchEvent(new MouseEvent("dblclick", { bubbles: true }));
    });
    expect(q("c-wrap")!.dataset.zoomed).toBe("false");
    expect(readDomain()).toEqual([20, 20000]);
    expect(readYRange()).toEqual([-24, 24]);
  });

  it("Home és End nagyított nézetben is csak a kurzort mozgatja, a nagyítást nem állítja vissza", () => {
    renderChart({ wheelZoom: "plain" });
    wheel("c-wrap", { deltaY: -120 });
    wheel("c-wrap", { deltaY: -120 });
    const zoomed = readDomain();

    act(() => {
      q("c-wrap")!.dispatchEvent(new KeyboardEvent("keydown", { key: "Home", bubbles: true }));
    });
    expect(q("c-wrap")!.dataset.zoomed).toBe("true");
    expect(readDomain()).toEqual(zoomed);
    expect(Number(q("c-wrap")!.dataset.cursor)).toBeCloseTo(zoomed[0], 6);

    act(() => {
      q("c-wrap")!.dispatchEvent(new KeyboardEvent("keydown", { key: "End", bubbles: true }));
    });
    expect(q("c-wrap")!.dataset.zoomed).toBe("true");
    expect(Number(q("c-wrap")!.dataset.cursor)).toBeCloseTo(zoomed[1], 6);
  });

  it("export: nagyítva a szövegexport továbbra is a teljes adatot adja, a képexport a látható tartományt rajzolja és kiírja alul", async () => {
    renderChart({ wheelZoom: "plain" });
    for (let i = 0; i < 4; i++) wheel("c-wrap", { deltaY: -120 });
    const [lo, hi] = readDomain();
    expect(lo).toBeGreaterThan(20);
    expect(hi).toBeLessThan(20000);

    // Szöveges export: a teljes 10 frekvenciapont (20 Hz-től 20 kHz-ig)
    act(() => q("c-export")!.click());
    const lines = textDownloads[0]!.content.trim().split("\n");
    expect(lines).toHaveLength(1 + FREQS.length);
    expect(lines[1]!).toMatch(/^20\.0000\t/);
    expect(lines.at(-1)!).toMatch(/^20000\.0\t/);

    // Képexport: az alsó sorban ott van a látható (nagyított) tartomány, nem 20,0 Hz – 20,0 kHz
    await act(async () => q("c-image")!.click());
    calls = [];
    await act(async () => q("c-image-save")!.click());
    await act(async () => new Promise((r) => setTimeout(r, 20)));
    const drawn = texts(imageCanvas!);
    const footer = drawn.find((s) => s.includes("–") && s.includes("Hz"))!;
    expect(footer).toBeDefined();
    expect(footer).not.toContain("20,0 Hz – 20,0 kHz");
  });

  it("megmaradás: újracsatolás után megmarad, és kisebb új adattartományba beszorul", () => {
    renderChart({
      wheelZoom: "plain",
      xAxis: { kind: "linTime", title: "Idő (ms)" },
      series: [{ id: "t", label: "ETC", colorIndex: 0, kind: "measured", x: [0, 100, 200], y: [0, -20, -40] }],
    });
    wheel("c-wrap", { deltaY: -120, clientX: PAD.l + (W - PAD.l - PAD.r) * 0.75 });
    wheel("c-wrap", { deltaY: -120, clientX: PAD.l + (W - PAD.l - PAD.r) * 0.75 });
    const saved = readDomain();
    expect(saved[1]).toBeGreaterThan(100);

    // Nézetváltás (eltávolítás és újracsatolás): a nagyítás megmarad
    act(() => root.render(<div />));
    renderChart({
      wheelZoom: "plain",
      xAxis: { kind: "linTime", title: "Idő (ms)" },
      series: [{ id: "t", label: "ETC", colorIndex: 0, kind: "measured", x: [0, 100, 200], y: [0, -20, -40] }],
    });
    expect(readDomain()).toEqual(saved);

    // Rövidebb új mérés [0, 120]: a felső határ beszorul 120-ba
    renderChart({
      wheelZoom: "plain",
      xAxis: { kind: "linTime", title: "Idő (ms)" },
      series: [{ id: "t", label: "ETC", colorIndex: 0, kind: "measured", x: [0, 60, 120], y: [0, -10, -30] }],
    });
    const clamped = readDomain();
    expect(clamped[0]).toBeGreaterThanOrEqual(0);
    expect(clamped[1]).toBeLessThanOrEqual(120);
  });

  it("telefon: kétujjas csippentés X-irányban nagyít, az egyujjas húzás a kurzoré marad", () => {
    renderChart({ wheelZoom: "ctrl" });
    // Egyujjas húzás: kurzor mozog, nagyítás nem változik
    pointer("c-wrap", "pointerdown", 1, 200);
    pointer("c-wrap", "pointermove", 1, 450);
    pointer("c-wrap", "pointerup", 1, 450);
    expect(q("c-wrap")!.dataset.zoomed).toBe("false");
    expect(Number(q("c-wrap")!.dataset.cursor)).toBeGreaterThan(1000);

    // Kétujjas szétnyitás (csippentés kifelé): X-nagyítás, a „Teljes nézet” gomb megjelenik
    pointer("c-wrap", "pointerdown", 1, 300);
    pointer("c-wrap", "pointerdown", 2, 400);
    pointer("c-wrap", "pointermove", 1, 250);
    pointer("c-wrap", "pointermove", 2, 450);
    pointer("c-wrap", "pointerup", 1, 250);
    pointer("c-wrap", "pointerup", 2, 450);
    expect(q("c-wrap")!.dataset.zoomed).toBe("true");
    expect(q("c-zoom-reset")).not.toBeNull();
    const [lo, hi] = readDomain();
    expect(lo).toBeGreaterThan(20);
    expect(hi).toBeLessThan(20000);
  });

  it("saját rajzolónál (pl. vízesés/CSD) a nagyítás ki van kapcsolva és nincs nagyítási súgó", () => {
    renderChart({
      wheelZoom: "plain",
      painter: () => ({ plot: { l: 50, t: 10, w: 600, h: 250 }, xOf: () => 100, invX: () => 1000, point: () => [100, 100] }),
    });
    const ev = wheel("c-wrap", { deltaY: -120 });
    expect(ev.defaultPrevented).toBe(false);
    expect(q("c-wrap")!.dataset.zoomed).toBe("false");
    expect(q("c-zoom-reset")).toBeNull();
    expect(q("c-legend")!.textContent).not.toContain("görgő: nagyítás");
  });

  it("Mérés nézet (MeasureStage): asztali nézetben sima görgő nagyít, telefonon csak Ctrl+görgő", () => {
    const res = {
      type: "measurement_result",
      channel: "left",
      freqs: FREQS,
      measured_dbs: FREQS.map((_, i) => i - 5),
      target_dbs: FREQS.map(() => 0),
      bands: [],
      snr_db: 40,
      point_count: 1,
      points: [{ id: 1, snr_db: 40, peak_db: -10, has_ir: true }],
    } as unknown as MeasurementResultMessage;
    useToolsStore.getState().ingestServerMessage(res);
    resetMeasure("response");

    // Asztali nézet (phone = false): sima görgő nagyít
    mockMedia(false);
    act(() => root.render(<MeasureStage />));
    expect(q("room-curve-canvas-legend")!.textContent).toContain("görgő: nagyítás");
    const deskEv = wheel("room-curve-canvas-wrap", { deltaY: -120 });
    expect(deskEv.defaultPrevented).toBe(true);
    expect(q("room-curve-canvas-wrap")!.dataset.zoomed).toBe("true");

    // Visszaállítás, majd telefonos töréspont (phone = true): sima görgő nem nagyít, nincs preventDefault, súgó nem csonkolódik
    act(() => useChartPrefs.setState({ zoom: {} }));
    mockMedia(true);
    act(() => root.render(<div />));
    act(() => root.render(<MeasureStage />));
    expect(q("room-curve-canvas-legend")!.textContent).toContain("Ctrl+görgő vagy két ujj: nagyítás");
    const hintEl = q("room-curve-canvas-legend")!.querySelector<HTMLElement>("span[title]");
    expect(hintEl?.className).toContain("whitespace-normal");
    expect(hintEl?.className).not.toContain("truncate");
    const phonePlain = wheel("room-curve-canvas-wrap", { deltaY: -120 });
    expect(phonePlain.defaultPrevented).toBe(false);
    expect(q("room-curve-canvas-wrap")!.dataset.zoomed).toBe("false");
    const phoneCtrl = wheel("room-curve-canvas-wrap", { deltaY: -120, ctrlKey: true });
    expect(phoneCtrl.defaultPrevented).toBe(true);
    expect(q("room-curve-canvas-wrap")!.dataset.zoomed).toBe("true");
  });

  it("gyors görgőlépések: két render nélküli görgőesemény ugyanannyit nagyít, mint két külön renderelt lépés (±1%)", () => {
    renderChart({ wheelZoom: "plain" });
    // Lassú referencia: két külön act (két render)
    wheel("c-wrap", { deltaY: -120 });
    wheel("c-wrap", { deltaY: -120 });
    const [slowLo, slowHi] = readDomain();
    const slowSpan = Math.log10(slowHi) - Math.log10(slowLo);

    // Visszaállítás alapra
    act(() => useChartPrefs.setState({ zoom: {} }));
    expect(readDomain()).toEqual([20, 20000]);

    // Gyors: két görgőesemény egyetlen act-ben, köztes render nélkül
    act(() => {
      const wrap = q("c-wrap")!;
      wrap.dispatchEvent(new WheelEvent("wheel", { deltaY: -120, clientX: W / 2, clientY: H / 2, bubbles: true, cancelable: true }));
      wrap.dispatchEvent(new WheelEvent("wheel", { deltaY: -120, clientX: W / 2, clientY: H / 2, bubbles: true, cancelable: true }));
    });
    const [fastLo, fastHi] = readDomain();
    const fastSpan = Math.log10(fastHi) - Math.log10(fastLo);
    expect(Math.abs(fastSpan - slowSpan) / slowSpan).toBeLessThan(0.01);
    expect(Math.abs(Math.log10(fastLo) - Math.log10(slowLo))).toBeLessThan(0.01);
    expect(Math.abs(Math.log10(fastHi) - Math.log10(slowHi))).toBeLessThan(0.01);
  });

  it("gyors csippentés: 80 → 200 px egy tickben (render nélkül) 2,5× nagyítást ad (±2%), mint lassan", () => {
    renderChart({ wheelZoom: "ctrl" });
    const fullSpan = Math.log10(20000) - Math.log10(20);
    const makePtr = (type: string, pointerId: number, clientX: number) => {
      const ev = new MouseEvent(type, { clientX, clientY: 150, bubbles: true, cancelable: true });
      Object.defineProperty(ev, "pointerId", { value: pointerId });
      Object.defineProperty(ev, "pointerType", { value: "touch" });
      return ev;
    };

    // Lassú referencia: minden esemény külön act-ben (renderrel közöttük)
    pointer("c-wrap", "pointerdown", 1, 310);
    pointer("c-wrap", "pointerdown", 2, 390);
    pointer("c-wrap", "pointermove", 1, 280);
    pointer("c-wrap", "pointermove", 2, 420);
    pointer("c-wrap", "pointermove", 1, 250);
    pointer("c-wrap", "pointermove", 2, 450);
    pointer("c-wrap", "pointerup", 1, 250);
    pointer("c-wrap", "pointerup", 2, 450);
    const [slowLo, slowHi] = readDomain();
    const slowZoom = fullSpan / (Math.log10(slowHi) - Math.log10(slowLo));
    expect(Math.abs(slowZoom - 2.5) / 2.5).toBeLessThan(0.02);

    // Visszaállítás alapra
    act(() => useChartPrefs.setState({ zoom: {} }));
    expect(readDomain()).toEqual([20, 20000]);

    // Gyors: 80 → 200 px egyetlen tickben, köztes render nélkül
    act(() => {
      const wrap = q("c-wrap")!;
      wrap.dispatchEvent(makePtr("pointerdown", 1, 310));
      wrap.dispatchEvent(makePtr("pointerdown", 2, 390));
      wrap.dispatchEvent(makePtr("pointermove", 1, 280));
      wrap.dispatchEvent(makePtr("pointermove", 2, 420));
      wrap.dispatchEvent(makePtr("pointermove", 1, 250));
      wrap.dispatchEvent(makePtr("pointermove", 2, 450));
      wrap.dispatchEvent(makePtr("pointerup", 1, 250));
      wrap.dispatchEvent(makePtr("pointerup", 2, 450));
    });
    const [fastLo, fastHi] = readDomain();
    const fastZoom = fullSpan / (Math.log10(fastHi) - Math.log10(fastLo));
    expect(Math.abs(fastZoom - 2.5) / 2.5).toBeLessThan(0.02);
    expect(Math.abs(fastZoom - slowZoom) / slowZoom).toBeLessThan(0.02);
  });

  it("csippentéskor a második ujj visszaállítja az első ujj előtti kurzort és rögzítést", () => {
    renderChart({ wheelZoom: "ctrl" });
    // Kiindulás: nem rögzített, 1000 Hz alapértelmezett kurzor
    expect(q("c-wrap")!.dataset.locked).toBe("false");
    expect(Number(q("c-wrap")!.dataset.cursor)).toBeCloseTo(1000, 3);

    // 1. ujj leérkezik máshol → ideiglenesen elmozdítja és rögzíti a kurzort
    pointer("c-wrap", "pointerdown", 1, 150);
    expect(q("c-wrap")!.dataset.locked).toBe("true");
    expect(Number(q("c-wrap")!.dataset.cursor)).toBeLessThan(500);

    // 2. ujj leérkezik (csippentés indul) → visszaáll az eredeti kurzor és rögzítetlenség
    pointer("c-wrap", "pointerdown", 2, 230);
    expect(q("c-wrap")!.dataset.locked).toBe("false");
    expect(Number(q("c-wrap")!.dataset.cursor)).toBeCloseTo(1000, 3);

    // Csippentés befejezése után is az eredeti kurzor és rögzítetlenség marad, közben nagyítva van
    pointer("c-wrap", "pointermove", 1, 110);
    pointer("c-wrap", "pointermove", 2, 270);
    pointer("c-wrap", "pointerup", 1, 110);
    pointer("c-wrap", "pointerup", 2, 270);
    expect(q("c-wrap")!.dataset.zoomed).toBe("true");
    expect(q("c-wrap")!.dataset.locked).toBe("false");
    expect(Number(q("c-wrap")!.dataset.cursor)).toBeCloseTo(1000, 3);

    // Ha a csippentés előtt rögzítve volt a kurzor, a csippentés után is azon a rögzített helyen marad
    act(() => {
      const clickEv = new MouseEvent("click", { clientX: 500, clientY: 150, bubbles: true });
      Object.defineProperty(clickEv, "pointerType", { value: "mouse" });
      q("c-wrap")!.dispatchEvent(clickEv);
    });
    const lockedBefore = Number(q("c-wrap")!.dataset.cursor);
    expect(q("c-wrap")!.dataset.locked).toBe("true");
    pointer("c-wrap", "pointerdown", 3, 180);
    pointer("c-wrap", "pointerdown", 4, 260);
    pointer("c-wrap", "pointermove", 3, 140);
    pointer("c-wrap", "pointermove", 4, 300);
    pointer("c-wrap", "pointerup", 3, 140);
    pointer("c-wrap", "pointerup", 4, 300);
    expect(q("c-wrap")!.dataset.locked).toBe("true");
    expect(Number(q("c-wrap")!.dataset.cursor)).toBeCloseTo(lockedBefore, 6);
  });
});
