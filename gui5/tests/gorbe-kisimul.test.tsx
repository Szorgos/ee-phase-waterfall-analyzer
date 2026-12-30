/**
 * „Eredeti / Feldolgozott” váltás a grafikonon: a görbe a 0 dB-es vonalra simul, majd vissza.
 * Az átmenet számítása tiszta függvény; a rajzot a valódi `EqSpectrumCanvas` adja, rajzműveleteket feljegyző vászonnal
 * és kézzel léptetett képkockákkal.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { FLATTEN_MS, flattenAt, flattenRunning, nextFlatten } from "@/dsp/curveFlatten";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { EqSpectrumCanvas } from "@/views/sound/EqSpectrumCanvas";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

describe("az átmenet számítása", () => {
  const go = (original: boolean, animate = true, scope = "a") => ({ original, animate, scope });

  it("az első rajz átmenet nélkül a végállapot", () => {
    const s = nextFlatten(null, go(true), 1000);
    expect(flattenAt(s, 1000)).toBe(1);
    expect(flattenRunning(s, 1000)).toBe(false);
  });

  it("0-ról 1-re lassulva halad, a végén pontosan 1, és utána nem fut", () => {
    const s = nextFlatten(nextFlatten(null, go(false), 0), go(true), 1000);
    const v = [0, 0.25, 0.5, 0.75, 1].map((p) => flattenAt(s, 1000 + p * FLATTEN_MS));
    expect(v[0]).toBe(0);
    expect(v[4]).toBe(1);
    for (let i = 1; i < v.length; i++) expect(v[i]!).toBeGreaterThan(v[i - 1]!);
    expect(v[1]! - v[0]!).toBeGreaterThan(v[4]! - v[3]!);
    expect(flattenRunning(s, 1000 + FLATTEN_MS - 1)).toBe(true);
    expect(flattenRunning(s, 1000 + FLATTEN_MS)).toBe(false);
    expect(nextFlatten(s, go(true), 1100)).toBe(s);
  });

  it("félúton megfordítva onnan folytatja, ahol tart", () => {
    const up = nextFlatten(nextFlatten(null, go(false), 0), go(true), 0);
    const mid = flattenAt(up, 80);
    expect(mid).toBeGreaterThan(0);
    expect(mid).toBeLessThan(1);
    const back = nextFlatten(up, go(false), 80);
    expect(flattenAt(back, 80)).toBe(mid);
    expect(flattenAt(back, 100)).toBeLessThan(mid);
    expect(flattenAt(back, 80 + FLATTEN_MS)).toBe(0);
  });

  it("csökkentett mozgásnál és más hatókörnél azonnal vált", () => {
    const off = nextFlatten(null, go(false), 0);
    for (const s of [nextFlatten(off, go(true, false), 10), nextFlatten(off, go(true, true, "b"), 10)]) {
      expect(flattenAt(s, 10)).toBe(1);
      expect(flattenRunning(s, 10)).toBe(false);
    }
  });
});

interface Stroke {
  width: number;
  alpha: number;
  dash: string;
  ys: number[];
}
let strokes: Stroke[] = [];
let arcs: Array<{ alpha: number; y: number }> = [];

function fakeContext() {
  let ys: number[] = [];
  const stack: Array<Record<string, unknown>> = [];
  const c: Record<string, unknown> = { globalAlpha: 1, lineWidth: 1, dash: "" };
  const noop = () => {};
  return Object.assign(c, {
    setTransform: noop,
    fillRect: noop,
    rect: noop,
    clip: noop,
    closePath: noop,
    fill: noop,
    fillText: noop,
    createLinearGradient: () => ({ addColorStop: noop }),
    measureText: () => ({ width: 20 }),
    save: () => stack.push({ globalAlpha: c.globalAlpha, lineWidth: c.lineWidth, dash: c.dash }),
    restore: () => Object.assign(c, stack.pop()),
    beginPath: () => (ys = []),
    moveTo: (_x: number, y: number) => ys.push(y),
    lineTo: (_x: number, y: number) => ys.push(y),
    arc: (_x: number, y: number) => arcs.push({ alpha: c.globalAlpha as number, y }),
    setLineDash: (d: number[]) => (c.dash = d.join(",")),
    stroke: () =>
      strokes.push({ width: c.lineWidth as number, alpha: c.globalAlpha as number, dash: c.dash as string, ys }),
  });
}

describe("a grafikon rajza", () => {
  const INITIAL = useDspStore.getState();
  let root: Root;
  let container: HTMLDivElement;
  let frames: Map<number, FrameRequestCallback>;
  let now = 0;
  let reduced = false;

  /** Egy képkocka `ms` múlva; visszaadja, hány rajz volt. */
  const frame = (ms: number) => {
    now += ms;
    const run = [...frames.values()];
    frames.clear();
    strokes = [];
    arcs = [];
    act(() => run.forEach((cb) => cb(now)));
    return run.length;
  };
  /** Kirajzolja a függő képkockákat; hibát ad, ha a kérés sosem fogy el. */
  const settle = () => {
    let n = 0;
    while (frames.size > 0) {
      frame(16);
      if (++n > 60) throw new Error("végtelen képkocka-kérés");
    }
    return n;
  };
  const redraw = () => {
    act(() => useDspStore.setState({ selectedBandIndex: useDspStore.getState().selectedBandIndex === 0 ? -1 : 0 }));
    frame(16);
  };
  const compare = (v: boolean) => act(() => useDspStore.setState({ ab: { ...useDspStore.getState().ab, eq: v } }));
  const main = () => strokes.find((s) => s.width === 2.2 && s.dash === "")!;
  const ghost = () => strokes.find((s) => s.width === 1.8 && s.dash === "6,4");
  const preampLine = () => strokes.find((s) => s.width === 1.3 && s.dash === "7,4")!;
  const swing = (s: Stroke) => Math.max(...s.ys) - Math.min(...s.ys);

  beforeEach(() => {
    now = 1000;
    reduced = false;
    frames = new Map();
    let id = 0;
    vi.stubGlobal("ResizeObserver", class { observe() {} disconnect() {} unobserve() {} });
    vi.spyOn(window, "requestAnimationFrame").mockImplementation((cb) => (frames.set(++id, cb), id));
    vi.spyOn(window, "cancelAnimationFrame").mockImplementation((i) => void frames.delete(i));
    window.matchMedia = ((q: string) => ({ matches: reduced && q.includes("reduced-motion") })) as never;
    vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation((() => fakeContext()) as never);
    vi.spyOn(HTMLCanvasElement.prototype, "getBoundingClientRect").mockReturnValue(
      { width: 800, height: 400, left: 0, top: 0, right: 800, bottom: 400, x: 0, y: 0 } as DOMRect
    );
    const b = INITIAL.bands[0]!;
    useDspStore.setState(INITIAL, true);
    useDspStore.setState({
      hasEngineState: true,
      modules: { ...INITIAL.modules, eq: true, convolver: false },
      bands: [{ ...b, type: 1, freq: 1000, gain: 8, q: 1 }],
      preamp: -3,
      eqAutoFit: true,
      selectedBandIndex: -1,
    });
    useAppStore.setState({ connectionPhase: "connected", occluded: false });
    document.documentElement.removeAttribute("data-gfx");
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
  });
  afterEach(() => {
    act(() => root.unmount());
    container.remove();
    useDspStore.setState(INITIAL, true);
    useAppStore.setState({ occluded: false });
    vi.restoreAllMocks();
    vi.unstubAllGlobals();
  });
  const mount = () => {
    act(() => root.render(<EqSpectrumCanvas />));
    settle();
  };

  it("Eredeti: kisimul, a halvány vonal és a pötty a helyén marad, a Preamp-vonal és a nézet nem mozdul, a rajz leáll", () => {
    mount();
    redraw();
    const full = main();
    const node = arcs[0]!;
    const pre = preampLine();
    const view = [useDspStore.getState().eqDbRange, useDspStore.getState().eqDbCenter];
    expect(swing(full)).toBeGreaterThan(20);
    expect(ghost()).toBeUndefined();

    compare(true);
    frame(16);
    expect(main().ys).toEqual(full.ys);
    frame(80);
    expect(swing(main())).toBeLessThan(swing(full));
    expect(swing(main())).toBeGreaterThan(0);
    expect(settle()).toBeLessThan(20);
    expect(swing(main())).toBe(0);
    expect(ghost()!.ys).toEqual(full.ys);
    expect(ghost()!.alpha).toBeCloseTo(0.42);
    expect(arcs[0]!.y).toBe(node.y);
    expect(arcs[0]!.alpha).toBeCloseTo(0.45);
    expect(preampLine().ys).toEqual(pre.ys);
    expect(preampLine().alpha).toBe(pre.alpha);
    expect([useDspStore.getState().eqDbRange, useDspStore.getState().eqDbCenter]).toEqual(view);
    expect(frames.size).toBe(0);

    compare(false);
    settle();
    expect(main().ys).toEqual(full.ys);
    expect(ghost()).toBeUndefined();
    expect(arcs[0]!.alpha).toBe(1);
  });

  it("Eredeti állásban átállított sávot a halvány vonal követi, a fő görbe a 0 dB-en marad", () => {
    mount();
    compare(true);
    settle();
    const before = ghost()!.ys;
    act(() =>
      useDspStore.setState({ bands: [{ ...useDspStore.getState().bands[0]!, gain: 4 }], eqDraggingBand: true })
    );
    settle();
    expect(ghost()!.ys).not.toEqual(before);
    expect(swing(main())).toBe(0);
  });

  it("betöltéskor, takarásban váltva, csökkentett mozgásnál és könnyített grafikánál nincs átmenet", () => {
    useDspStore.setState({ hasEngineState: false });
    mount();
    // a motor első állapota már „Eredeti”
    act(() => useDspStore.setState({ hasEngineState: true, ab: { ...useDspStore.getState().ab, eq: true } }));
    frame(16);
    expect(swing(main())).toBe(0);

    act(() => useAppStore.setState({ occluded: true }));
    compare(false);
    act(() => useAppStore.setState({ occluded: false }));
    frame(16);
    expect(ghost()).toBeUndefined();
    expect(swing(main())).toBeGreaterThan(20);

    reduced = true;
    compare(true);
    frame(16);
    expect(swing(main())).toBe(0);
    reduced = false;
    document.documentElement.setAttribute("data-gfx", "low");
    compare(false);
    frame(16);
    expect(ghost()).toBeUndefined();
    document.documentElement.removeAttribute("data-gfx");
  });

  it("kikapcsolt Equalizernél a mai halvány, szaggatott rajz marad", () => {
    mount();
    act(() => useDspStore.setState({ modules: { ...useDspStore.getState().modules, eq: false } }));
    settle();
    expect(main()).toBeUndefined();
    expect(swing(ghost()!)).toBeGreaterThan(20);
    expect(arcs[0]!.alpha).toBeCloseTo(0.45);
  });
});
