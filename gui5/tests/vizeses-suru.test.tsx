/**
 * Sűrű vízesés: a kérés (tartomány, régebbi motor, leváltott kérés) az élő nézeten át, és a korábbi, álló rajzoló (`CsdPlot`) a
 * szint szerinti színnel és a kurzor három adatával. A `csd_left.json` a valódi (régebbi) motor 30 × 200-as válasza; a sűrű válasz
 * ebből áll elő. A forgatható kép tesztjei: `vizeses-3d.test.tsx`.
 */
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisCsdResult, ClientMessage } from "@/ws/protocol";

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

import { paintChart } from "@/components/chart/bandStrip";
import { useChartPrefs } from "@/components/chart/chartPrefs";
import { CsdPlot, csdDepth, csdHit, type CsdGeometry } from "@/components/dialogs/RoomAnalysisPlots";
import { csdRequest, DECAY_BANDS } from "@/dsp/noiseRing";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { heatColors } from "@/theme/heatRamp";
import { readMeasurePrefs } from "@/views/measure/measureStore";
import { availableGroups } from "@/views/measure/measureViews";
import { click, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const OLD = JSON.parse(fs.readFileSync(path.resolve(__dirname, "fixtures/room-analysis/csd_left.json"), "utf8")) as AnalysisCsdResult;
const POINT = OLD.point_id;
/** Sűrű válasz: 120 szelet × 240 frekvencia, ismert szintekkel (minden szelet egyenletesen halkul). */
const DENSE: AnalysisCsdResult = {
  ...OLD,
  t_ms: Array.from({ length: 120 }, (_, i) => (300 * i) / 119),
  f: Array.from({ length: 240 }, (_, k) => 20 * 1000 ** (k / 239)),
  db: Array.from({ length: 120 }, (_, i) => Array.from({ length: 240 }, (_, k) => -1 - 0.4 * i - 0.02 * k)),
};

const DARK = { "--surface-0": "#0c0f13", "--ink": "#edf1f6", "--series-1": "#5aa2ff", "--series-6": "#e8d44d", "--series-red": "#ff6b6b" };
interface Op {
  op: "stroke" | "fill";
  style: unknown;
  n: number;
}
let ops: Op[] = [];
beforeAll(() => {
  loadI18nAndRo();
  for (const [k, v] of Object.entries(DARK)) document.documentElement.style.setProperty(k, v);
  let n = 0;
  const store: Record<string | symbol, unknown> = {};
  const rec: Record<string, unknown> = {
    beginPath: () => (n = 0),
    moveTo: () => n++,
    lineTo: () => n++,
    stroke: () => ops.push({ op: "stroke", style: store.strokeStyle, n }),
    fill: () => ops.push({ op: "fill", style: store.fillStyle, n }),
    measureText: () => ({ width: 0 }),
    createLinearGradient: (_x0: number, y0: number, _x1: number, y1: number) => {
      const stops: Array<[number, string]> = [];
      return { y0, y1, stops, addColorStop: (p: number, c: string) => stops.push([p, c]) };
    },
  };
  const ctx = new Proxy(store, { get: (t, p) => (p in rec ? rec[p as string] : p in t ? t[p] : () => undefined), set: (t, p, v) => ((t[p] = v), true) });
  HTMLCanvasElement.prototype.getContext = (() => ctx) as unknown as HTMLCanvasElement["getContext"];
  Element.prototype.getBoundingClientRect = () =>
    ({ left: 0, top: 0, right: 900, bottom: 420, width: 900, height: 420, x: 0, y: 0, toJSON: () => ({}) }) as DOMRect;
});

type Req = Extract<ClientMessage, { type: "analysis_request"; point_id: number }>;
const reqs = () => sent.filter((m) => m.type === "analysis_request") as Req[];
const lastReq = () => reqs()[reqs().length - 1]!;
const deliver = (msg: object, req = lastReq().req) => act(() => useToolsStore.getState().ingestServerMessage({ ...msg, req } as never));

let container: HTMLDivElement;
let root: Root;
beforeEach(() => {
  ops = [];
  sent.length = 0;
  localStorage.clear();
  useChartPrefs.setState({ hidden: {}, table: {}, zoom: {} });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useDspStore.setState({ caps: ["library", "room_analysis"] });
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
  resetMeasure("csd");
  renderMeasure(root);
};
const cursorText = () => q("room-csd-canvas-cursor-x")!.textContent!;
const key = (k: string, shiftKey = false) =>
  act(() => void q("room-csd-canvas-wrap")!.dispatchEvent(new KeyboardEvent("keydown", { key: k, shiftKey, bubbles: true, cancelable: true })));

describe("Nézet", () => {
  it("a Lecsengés csoport első nézete; a Spektrogramhoz és a zengésekhez újabb motor kell", () => {
    const ids = (caps: string[]) => availableGroups(caps).find((g) => g.id === "decay")?.views;
    expect(ids(["room_analysis", "room_resonances", "room_spectrogram"])).toEqual(["csd", "spectrogram", "noise"]);
    expect(ids(["room_analysis"])).toEqual(["csd"]);
  });
});

describe("Kérés", () => {
  /** A tartomány állítása után a kérés rövid nyugalom után megy el. */
  const settle = () => act(() => new Promise<void>((r) => setTimeout(r, 340)));

  it("120 szelet × 240 frekvencia, a cellakorláton belül; a „Tartomány” saját képet kér, a visszaállított a meglévőt mutatja", async () => {
    open();
    expect(lastReq()).toMatchObject({ kind: "csd", slices: 120, points: 240, f_min: 20, f_max: 20000, range_ms: 300 });
    expect(lastReq().slices! * lastReq().points!).toBeLessThanOrEqual(30000);
    deliver(DENSE);
    await act(async () => q("room-csd-canvas-range")!.click());
    click(q("room-csd-canvas-range-bass"));
    await settle();
    expect(lastReq()).toMatchObject({ kind: "csd", slices: 120, points: 240, f_min: 10, f_max: 200, range_ms: 300 });
    expect(q("room-csd-canvas")).not.toBeNull(); // addig az előző kép látszik
    deliver(DENSE);
    const n = reqs().length;
    click(q("room-csd-canvas-range-reset"));
    await settle();
    expect(reqs()).toHaveLength(n);
    expect(csdRequest(DECAY_BANDS.low)).not.toEqual(csdRequest(DECAY_BANDS.full));
  });

  it("az idő az alap 300 ms-nál hosszabb is lehet, a szint új kérés nélkül állítható", async () => {
    open();
    deliver(DENSE);
    await act(async () => q("room-csd-canvas-range")!.click());
    const set = (id: string, v: string) =>
      act(() => {
        const el = q(id) as HTMLInputElement;
        Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, v);
        el.dispatchEvent(new Event("input", { bubbles: true }));
      });
    set("room-csd-canvas-range-y-lo", "-30");
    await settle();
    expect(reqs()).toHaveLength(1);
    set("room-csd-canvas-range-t-hi", "1000");
    await settle();
    expect(lastReq()).toMatchObject({ kind: "csd", range_ms: 1000 });
    set("room-csd-canvas-range-t-hi", "1001");
    expect(q("room-csd-canvas-range-t-error")?.textContent).toContain("1000");
  });

  it("régebbi motor: a visszavágott 30 × 200-as válasz hibaüzenet nélkül kirajzolódik", () => {
    open();
    deliver(OLD);
    expect(q("room-csd-canvas")).not.toBeNull();
    expect(q("room-csd-canvas-state")).toBeNull();
    expect(q("room-an-csd-note")?.textContent).toContain("30 szelet");
  });

  it("leváltott kérés (SUPERSEDED): nem hiba; a nézet magától újrakéri, ha ez a tartomány látszik", () => {
    open();
    const first = lastReq().req;
    act(() =>
      useToolsStore.getState().ingestServerMessage({ type: "measurement_error", step_id: "analysis_csd", error: "SUPERSEDED", point_id: POINT, channel: "left", kind: "csd", req: first, message: "" } as never)
    );
    expect(q("room-an-error")).toBeNull();
    expect(reqs()).toHaveLength(2);
    expect(lastReq().req).not.toBe(first);
    deliver(DENSE);
    expect(q("room-csd-canvas")).not.toBeNull();
  });
});

/** Az álló rajzoló közvetlenül: a felületen már nem ez látszik. */
const plot = (colorBy: "level" | "time" = "level", scale: "tea" | "multi" = "tea") =>
  act(() => root.render(<CsdPlot result={DENSE} label="CSD" seriesLabel="1" colorIndex={0} colorBy={colorBy} scale={scale} exportName="x" lang="hu" t={(k) => k} heightClass="h-[420px]" />));

describe("Sávnevek a kép fölött", () => {
  it("a hátsó szelethez igazodnak, akkor is, ha a kurzor más szeleten áll", () => {
    let slice = 0;
    const seen: number[] = [];
    const painter = () => ({ plot: { l: 0, t: 0, w: 900, h: 300 }, xOf: (x: number) => x + slice, stripX: (x: number) => x, invX: (x: number) => x, point: () => null });
    const ctx = document.createElement("canvas").getContext("2d")!;
    for (slice of [0, 80]) {
      paintChart(painter, ctx, 900, 300, {} as never, [], [20, 200], null, { height: 10, draw: (_c, g) => void seen.push(g.xOf(100)) });
    }
    expect(seen).toEqual([100, 100]);
  });
});

describe("Szín", () => {
  const grads = () => ops.filter((o) => o.op === "fill" && o.n === 242).map((o) => o.style as { y0: number; y1: number; stops: Array<[number, string]> });

  it("szint: minden szelet kitöltése a spektrogrammal közös skála, alulról felfelé; mindkét skálával", () => {
    plot();
    const g = grads();
    expect(g).toHaveLength(120);
    const lut = (scale: "tea" | "multi") => heatColors(scale, { bg: DARK["--surface-0"] }, 24);
    for (const x of g) {
      expect(x.y0).toBeGreaterThan(x.y1);
      expect(x.stops.map((s) => s[1])).toEqual(lut("tea"));
    }
    // a szeletek vonala ritkítva: nem sötétíti be a felületet
    const lines = ops.filter((o) => o.op === "stroke" && o.n === 240).length;
    expect(lines).toBeGreaterThan(8);
    expect(lines).toBeLessThan(60);
    // felsorolás nincs, de a kurzorsor és az eszközök megvannak
    expect(q("room-csd-canvas-legend-s0")).toBeNull();
    for (const id of ["cursor-x", "table-toggle", "export", "image"]) expect(q(`room-csd-canvas-${id}`), id).not.toBeNull();
    ops = [];
    plot("level", "multi");
    expect(grads()[0]!.stops.map((s) => s[1])).toEqual(lut("multi"));
  });

  it("idő: a korábbi sárga → piros → kék vonalak, háttérszínű takarással és jelmagyarázattal", () => {
    plot("time");
    const strokes = ops.filter((o) => o.op === "stroke" && o.n === 240).map((o) => o.style);
    expect(strokes).toHaveLength(120);
    expect([strokes[0], strokes[119]]).toEqual([DARK["--series-6"], DARK["--series-1"]]);
    expect(ops.filter((o) => o.op === "fill" && o.n === 242).every((o) => o.style === DARK["--surface-0"])).toBe(true);
    expect(q("room-csd-canvas-legend-s0")).not.toBeNull();
  });
});

describe("Kurzor: frekvencia, idő, szint", () => {
  it("billentyűzet: ← → frekvencia, ↑ ↓ idő; az érték a motor cellája", () => {
    plot();
    key("Home");
    expect(cursorText()).toContain("20,0 Hz");
    expect(cursorText()).toContain("0,0 ms · −1,0 dB");
    key("ArrowDown", true);
    expect(cursorText()).toContain(`${(3000 / 119).toFixed(1).replace(".", ",")} ms · −5,0 dB`);
    key("ArrowUp");
    expect(cursorText()).toContain("−4,6 dB");
    for (let i = 0; i < 20; i++) key("ArrowDown", true);
    expect(cursorText()).toContain("300 ms · −48,6 dB");
    key("End");
    expect(cursorText()).toContain("20,0 kHz");
    expect(cursorText()).toContain("300 ms · −53,4 dB");
  });

  it("a mutató alatti, legelöl lévő felületet találja el", () => {
    const n = 5;
    const g: CsdGeometry = {
      xOf: (f, s) => 100 * Math.log10(f) + 50 * csdDepth(s, n),
      freqAt: (px, s) => 10 ** ((px - 50 * csdDepth(s, n)) / 100),
      baseY: (s) => 400 - 100 * csdDepth(s, n),
      yOf: (db, s) => 400 - 100 * csdDepth(s, n) - (db + 60) * 2,
    };
    const f = [10, 100, 1000];
    const flat = Array.from({ length: n }, () => [-30, -30, -30]);
    // 100 Hz fölött, közvetlenül az első szelet felülete alatt: az első szelet
    expect(csdHit(g, f, flat, g.xOf(100, 4), 350)).toEqual({ slice: 4, hz: 100 });
    // kicsivel a teteje fölött már a mögötte lévő látszik
    expect(csdHit(g, f, flat, g.xOf(100, 3), g.yOf(-30, 3) + 2).slice).toBe(3);
    // minden fölött: a hátsó a legközelebbi
    expect(csdHit(g, f, flat, g.xOf(100, 0), 10).slice).toBe(0);
  });

  it("a kész nézeten az egér a szeletet is viszi; rögzítve nem mozdul", () => {
    act(() => root.render(<CsdPlot result={DENSE} label="CSD" seriesLabel="1" colorIndex={0} colorBy="level" t={(k) => k} heightClass="h-[420px]" />));
    const wrap = q("room-csd-canvas-wrap")!;
    const move = (x: number, y: number) =>
      act(() => {
        const e = new MouseEvent("pointermove", { clientX: x, clientY: y, bubbles: true });
        Object.defineProperty(e, "pointerType", { value: "mouse" });
        wrap.dispatchEvent(e);
      });
    move(300, 370);
    const front = cursorText();
    move(500, 150);
    const back = cursorText();
    const ms = (s: string) => Number(/([\d,]+) ms/.exec(s)![1]!.replace(",", "."));
    expect(ms(front)).toBeGreaterThan(ms(back));
    act(() => void wrap.dispatchEvent(new MouseEvent("click", { clientX: 500, clientY: 150, bubbles: true })));
    move(300, 370);
    expect(cursorText()).toBe(back);
  });
});
