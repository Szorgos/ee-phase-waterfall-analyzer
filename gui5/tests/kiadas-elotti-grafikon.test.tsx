/**
 * Kiadás előtti javítás (5.3.0), A lépés:
 *  1. A közös `MeasureChart` a rajzot a keret szegélyén BELÜLI méretre készíti (a vásznak `absolute inset-0`-val ezt
 *     töltik ki), és a mutatót is ehhez a sarokhoz méri. Korábban a `getBoundingClientRect()` szegélyes méretéből
 *     rajzolt: a kép 2 px-szel összenyomódott, a kurzor 1 px-szel elcsúszott.
 *  2. Az S10 túltöltés-sávozása kereszt-sávozás `--danger` színnel, hogy sötét témán se mosódjon össze a javítható sáv
 *     narancs (`--accent`) kitöltésével.
 *
 * A jsdom nem méretez: a teszt a külső (`getBoundingClientRect`) és a belső (`clientWidth/Height`, `clientLeft/Top`)
 * méretet is megadja, és a valódi komponenst rendereli.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterAll, afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

vi.mock("@/ws/session", () => ({
  sendEngineMessage: () => true,
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
}));

import { chartInnerBox, MeasureChart } from "@/components/chart/MeasureChart";
import { useChartPrefs } from "@/components/chart/chartPrefs";
import type { ChartSeries } from "@/components/chart/chartModel";
import { useAppStore } from "@/store/appStore";
import { HATCH_ALPHA, HATCH_TOKEN, phaseSmoothHighlightLayer, type HighlightSpan } from "@/views/measure/phaseSmoothHighlight";

/** A keret: 1 px-es szegély, belül 600 × 200 px. */
const INNER_W = 600;
const INNER_H = 200;
const BORDER = 1;

type Geo = { left: number; top: number; outerW: number; outerH: number; border: number };
let geo: Geo = { left: 0, top: 0, outerW: INNER_W, outerH: INNER_H, border: 0 };

const saved: Record<string, PropertyDescriptor | undefined> = {};
const PROPS = ["clientWidth", "clientHeight", "clientLeft", "clientTop"] as const;
let origRect: typeof Element.prototype.getBoundingClientRect;

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
  class RO {
    observe() {}
    disconnect() {}
    unobserve() {}
  }
  (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = RO;
  const ctx = new Proxy({} as Record<string | symbol, unknown>, {
    get: (target, prop) => (prop in target ? target[prop] : () => ({ width: 0 })),
    set: (target, prop, value) => {
      target[prop] = value;
      return true;
    },
  });
  HTMLCanvasElement.prototype.getContext = (() => ctx) as unknown as HTMLCanvasElement["getContext"];
  origRect = Element.prototype.getBoundingClientRect;
  // Csak a grafikon kerete (`…-wrap`) kap szegélyes geometriát; minden más elem a belső méretet adja.
  const isWrap = (el: Element) => (el as HTMLElement).dataset?.testid === "tc-wrap";
  Element.prototype.getBoundingClientRect = function (this: Element) {
    const g = geo;
    const w = isWrap(this) ? g.outerW : INNER_W;
    const h = isWrap(this) ? g.outerH : INNER_H;
    return { left: g.left, top: g.top, right: g.left + w, bottom: g.top + h, width: w, height: h, x: g.left, y: g.top, toJSON: () => ({}) } as DOMRect;
  };
  for (const p of PROPS) saved[p] = Object.getOwnPropertyDescriptor(Element.prototype, p);
  const def = (p: (typeof PROPS)[number], fn: (el: HTMLElement) => number) =>
    Object.defineProperty(Element.prototype, p, { configurable: true, get(this: HTMLElement) { return fn(this); } });
  def("clientWidth", (el) => (isWrap(el) ? geo.outerW - 2 * geo.border : 0));
  def("clientHeight", (el) => (isWrap(el) ? geo.outerH - 2 * geo.border : 0));
  def("clientLeft", (el) => (isWrap(el) ? geo.border : 0));
  def("clientTop", (el) => (isWrap(el) ? geo.border : 0));
});

afterAll(() => {
  Element.prototype.getBoundingClientRect = origRect;
  for (const p of PROPS) {
    const d = saved[p];
    if (d) Object.defineProperty(Element.prototype, p, d);
    else delete (Element.prototype as unknown as Record<string, unknown>)[p];
  }
});

const GRID: number[] = [];
for (let f = 20; f <= 20000 * 1.0001; f *= Math.pow(2, 1 / 24)) GRID.push(f);
const SERIES: ChartSeries[] = [
  { id: "s0", label: "Mért", colorIndex: 0, kind: "measured", x: GRID, y: GRID.map((f) => 6 * Math.log2(f / 1000)) },
];

describe("A lépés: a MeasureChart a szegélyen belüli területre rajzol", () => {
  let container: HTMLDivElement;
  let root: Root;
  beforeEach(() => {
    useChartPrefs.setState({ hidden: {}, table: {} });
    useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
  });
  afterEach(() => {
    act(() => root.unmount());
    container.remove();
  });

  const render = () =>
    act(() =>
      root.render(
        <MeasureChart
          testId="tc"
          label="Próba"
          xAxis={{ kind: "logFreq", title: "Frekvencia (Hz)", domain: [20, 20000] }}
          yAxis={{ title: "Szint (dB)", unit: "dB", range: [-24, 24], decimals: 1, signed: true }}
          series={SERIES}
          exportName="proba"
        />
      )
    );
  const q = (id: string) => container.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
  const moveTo = (clientX: number) =>
    act(() => {
      const ev = new MouseEvent("pointermove", { clientX, clientY: geo.top + 50, bubbles: true });
      Object.defineProperty(ev, "pointerType", { value: "mouse" });
      q("tc-wrap")!.dispatchEvent(ev);
    });

  it("chartInnerBox: a szegélyt levonja; elrendezés nélkül (jsdom, kliensméret 0) a külső méret marad", () => {
    const el = document.createElement("div");
    el.dataset.testid = "tc-wrap";
    geo = { left: 10, top: 20, outerW: INNER_W + 2, outerH: INNER_H + 2, border: BORDER };
    expect(chartInnerBox(el)).toEqual({ left: 11, top: 21, width: INNER_W, height: INNER_H });
    const plain = document.createElement("div");
    expect(chartInnerBox(plain)).toEqual({ left: 10, top: 20, width: INNER_W, height: INNER_H });
  });

  it("a vászon pixelmérete a belső méret, nem a szegélyes (602 × 202 → 600 × 200)", () => {
    geo = { left: 10, top: 20, outerW: INNER_W + 2, outerH: INNER_H + 2, border: BORDER };
    render();
    const base = q("tc") as HTMLCanvasElement;
    const over = q("tc-cursor") as HTMLCanvasElement;
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    expect(base.width).toBe(INNER_W * dpr);
    expect(base.height).toBe(INNER_H * dpr);
    expect(over.width).toBe(INNER_W * dpr);
    expect(over.height).toBe(INNER_H * dpr);
  });

  it("a mutató a belső sarokhoz mér: ugyanaz a belső pont ugyanazt a frekvenciát adja szegéllyel és nélküle", () => {
    // Szegély nélkül: a belső terület 10-nél kezdődik
    geo = { left: 10, top: 20, outerW: INNER_W, outerH: INNER_H, border: 0 };
    render();
    moveTo(10 + 300);
    const ref = Number(q("tc-wrap")!.dataset.cursor);
    expect(ref).toBeGreaterThan(20);
    act(() => root.unmount());
    root = createRoot(container);
    // Szegéllyel: a keret külső sarka 9-nél, a belső terület ugyanúgy 10-nél kezdődik és 600 px széles
    geo = { left: 9, top: 19, outerW: INNER_W + 2, outerH: INNER_H + 2, border: BORDER };
    render();
    moveTo(10 + 300);
    expect(Number(q("tc-wrap")!.dataset.cursor)).toBeCloseTo(ref, 6);
  });
});

describe("A lépés: az S10 sávozás elválik a javítható sávtól", () => {
  it("kereszt-sávozás a --danger színnel, 0,7 átlátszósággal; a --warn nem kell hozzá", () => {
    expect(HATCH_TOKEN).toBe("--danger");
    expect(HATCH_ALPHA).toBe(0.7);
    const span: HighlightSpan = { kind: "over", x: [100, 120, 140], top: [3, 4, 3], bottom: [1, 1, 1] };
    const layer = phaseSmoothHighlightLayer([span], true)!;
    const strokes: unknown[] = [];
    const alphas: unknown[] = [];
    const moves: [number, number][] = [];
    const ctx = new Proxy({} as Record<string, unknown>, {
      get: (_t, p) =>
        p === "moveTo" ? (x: number, y: number) => moves.push([x, y]) : typeof p === "string" ? () => {} : undefined,
      set: (_t, p, v) => {
        if (p === "strokeStyle") strokes.push(v);
        if (p === "globalAlpha") alphas.push(v);
        return true;
      },
    }) as unknown as CanvasRenderingContext2D;
    layer(ctx, {
      plot: { l: 0, t: 10, w: 600, h: 300 },
      xOf: (f) => Math.log10(f / 10) * 180,
      yOf: (v) => 310 - v * 5,
      domain: [10, 20000],
      yRange: [0, 60],
      colors: { text: "#000", ui: { "--warn": "#c80", "--accent": "#b45309", "--danger": "#ef4444" } } as never,
    });
    expect(strokes).toContain("#ef4444");
    expect(strokes).not.toContain("#c80");
    expect(alphas).toContain(0.7);
    // Két irány: a sávozó vonalak a rajz aljáról ÉS a tetejéről is indulnak
    const fromBottom = moves.filter(([, y]) => y === 310).length;
    const fromTop = moves.filter(([, y]) => y === 10).length;
    expect(fromBottom).toBeGreaterThan(5);
    expect(fromTop).toBeGreaterThan(5);
  });
});
