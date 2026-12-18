/**
 * Mérés-felület 1 (2026-12-18, `terv-meres-felulet-2026-12-18.md` B1, B4, B5), a valódi komponenseken:
 * - B1: a kijelölt pont feliratos „IR letöltése (WAV)” gombja ugyanazt a letöltést indítja, mint a ⋯ menü;
 * - B4: a vízesés (CsdPlot) szeletsorrendje és iránya: a 0 ms-os szelet hátul, fent, és először rajzolódik;
 * - B5: a csatornaszínek (bal kék, jobb `--series-red`, cél `--series-6`) és a vízesés időskálája.
 *
 * A vászon egy rögzítő 2D-környezet: minden `stroke` és `fill` a stílusával és az útvonal pontjaival kerül a listába.
 */
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisCsdResult, ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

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
}));
const downloads: { name: string; bytes: Uint8Array }[] = [];
vi.mock("@/dsp/roomIrExport", async (orig) => {
  const real = await orig<typeof import("@/dsp/roomIrExport")>();
  return { ...real, triggerBinaryDownload: (name: string, bytes: Uint8Array) => downloads.push({ name, bytes }) };
});

import { CsdPlot, csdDepth } from "@/components/dialogs/RoomAnalysisPlots";
import { RoomCurveCanvas } from "@/components/dialogs/RoomCurveCanvas";
import { useChartPrefs } from "@/components/chart/chartPrefs";
import { buildAeirFrame } from "@/dsp/irBinary";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { CSD_TIME_RAMP, mixHex, paintCss, resolvePaint, SERIES_RED } from "@/theme/chartSeries";
import { useMeasureStore } from "@/views/measure/measureStore";
import { click, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const CSD = JSON.parse(
  fs.readFileSync(path.resolve(__dirname, "fixtures/room-analysis/csd_left.json"), "utf8")
) as AnalysisCsdResult;

// A sötét készlet (tokens.css), a dokumentumra téve: a rajzoló a `getComputedStyle`-ból olvassa.
const DARK = {
  "--surface-0": "#0c0f13",
  "--series-1": "#5aa2ff",
  "--series-2": "#ffa94d",
  "--series-3": "#c99bff",
  "--series-4": "#3fd0e0",
  "--series-5": "#ff7fb5",
  "--series-6": "#e8d44d",
  "--series-red": "#ff6b6b",
};

interface Op {
  op: "stroke" | "fill";
  style: string;
  pts: Array<[number, number]>;
}
let ops: Op[] = [];

beforeAll(() => {
  loadI18nAndRo();
  for (const [k, v] of Object.entries(DARK)) document.documentElement.style.setProperty(k, v);
  let path: Array<[number, number]> = [];
  const store: Record<string | symbol, unknown> = {};
  const rec = {
    beginPath: () => {
      path = [];
    },
    moveTo: (x: number, y: number) => path.push([x, y]),
    lineTo: (x: number, y: number) => path.push([x, y]),
    stroke: () => ops.push({ op: "stroke", style: String(store.strokeStyle), pts: path }),
    fill: () => ops.push({ op: "fill", style: String(store.fillStyle), pts: path }),
    measureText: () => ({ width: 0 }),
  } as Record<string, unknown>;
  const ctx = new Proxy(store, {
    get: (t, p) => (p in rec ? rec[p as string] : p in t ? t[p] : () => undefined),
    set: (t, p, v) => {
      t[p] = v;
      return true;
    },
  });
  HTMLCanvasElement.prototype.getContext = (() => ctx) as unknown as HTMLCanvasElement["getContext"];
  Element.prototype.getBoundingClientRect = () =>
    ({ left: 0, top: 0, right: 800, bottom: 400, width: 800, height: 400, x: 0, y: 0, toJSON: () => ({}) }) as DOMRect;
});

let container: HTMLDivElement;
let root: Root;
beforeEach(() => {
  ops = [];
  sent.length = 0;
  downloads.length = 0;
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

const t = (k: string) => k;

describe("B1: IR letöltése (WAV) gomb a kijelölt pontnál", () => {
  const P1 = 3;
  const P2 = 7;
  beforeEach(() => {
    useDspStore.setState({ caps: ["library"] });
    useToolsStore.setState((prev) => ({
      room: {
        ...prev.room,
        channel: "left",
        result: { channel: "left", point_count: 2 } as never,
        pointCount: 2,
        points: [
          { id: P1, snr_db: 40, peak_db: -10, has_ir: true },
          { id: P2, snr_db: 38, peak_db: -11, has_ir: false },
        ],
        irBusy: null,
        irError: null,
      },
    }));
    resetMeasure("response");
  });

  it("csak a kijelölt, IR-rel rendelkező pontnál látszik, felirattal", () => {
    renderMeasure(root);
    act(() => useMeasureStore.getState().selectPoint(P1));
    const btn = q(`meas-point-wav-${P1}-left`);
    expect(btn).not.toBeNull();
    expect(btn!.textContent).toBe("IR letöltése (WAV)");
    expect(q(`meas-point-${P1}`)!.contains(btn)).toBe(true);
    // a ⋯ gomb keretes, és az ikonja nem nyomódik 0 px-re (aq-btn-icon: belső margó nélkül), 16 px-es
    const menu = q(`meas-point-menu-${P1}`)!;
    expect(menu.className).toContain("aq-btn-icon");
    expect(menu.className).not.toContain("aq-btn-ghost");
    expect(menu.querySelector("svg")?.getAttribute("width")).toBe("16");
    // a másik pontnak nincs IR-je, és nincs is kijelölve
    expect(q(`meas-point-wav-${P2}-left`)).toBeNull();
    act(() => useMeasureStore.getState().selectPoint(P2));
    expect(q(`meas-point-wav-${P1}-left`)).toBeNull();
    expect(q(`meas-point-wav-${P2}-left`)).toBeNull();
  });

  it("kattintásra a meglévő letöltési út fut: `measurement_ir_get`, majd a kért keretből WAV-fájl", () => {
    renderMeasure(root);
    act(() => useMeasureStore.getState().selectPoint(P1));
    click(q(`meas-point-wav-${P1}-left`));
    expect(sent.at(-1)).toEqual({ type: "measurement_ir_get", point_id: P1, channel: "left" });
    expect(useToolsStore.getState().room.irBusy).toMatch(new RegExp(`^${P1}:left:wav`));
    // számolás közben tiltott
    expect((q(`meas-point-wav-${P1}-left`) as HTMLButtonElement).disabled).toBe(true);
    const a = new Float32Array(480).map((_, i) => Math.exp(-i / 50));
    const frame = buildAeirFrame({ name: `aqmeas:${P1}:left`, sr: 48000, channels: [a], frames: a.length });
    act(() => useToolsStore.getState().ingestBinary(frame.buffer.slice(frame.byteOffset, frame.byteOffset + frame.byteLength) as ArrayBuffer));
    expect(downloads).toHaveLength(1);
    expect(downloads[0]!.name).toMatch(/^aqulify_room_p\d+_left\.wav$/);
    expect((q(`meas-point-wav-${P1}-left`) as HTMLButtonElement).disabled).toBe(false);
  });

  it("kapcsolat nélkül tiltott, és nem küld semmit", () => {
    useAppStore.setState({ connectionPhase: "disconnected" });
    renderMeasure(root);
    act(() => useMeasureStore.getState().selectPoint(P1));
    const btn = q(`meas-point-wav-${P1}-left`) as HTMLButtonElement;
    expect(btn.disabled).toBe(true);
    click(btn);
    expect(sent.filter((m) => m.type === "measurement_ir_get")).toHaveLength(0);
  });
});

describe("B4 + B5: a vízesés iránya, sorrendje és időbeli színezése", () => {
  const render = () =>
    act(() =>
      root.render(<CsdPlot result={CSD} label="CSD" seriesLabel="#1" colorIndex={2} t={t} heightClass="h-[400px]" />)
    );
  const nf = CSD.f.length;
  const slices = CSD.db.length;

  it("a 0 ms-os szelet hátul (fent, jobbra), a későbbiek előre lépnek, és a rajzolás az idő szerint halad", () => {
    expect(slices).toBeGreaterThan(2);
    expect(csdDepth(0, slices)).toBe(1);
    expect(csdDepth(slices - 1, slices)).toBe(0);
    render();
    // szeletenként egy kitöltés (alapvonal → görbe → alapvonal), utána a vonal
    const fills = ops.filter((o) => o.op === "fill" && o.pts.length === nf + 2);
    const strokes = ops.filter((o) => o.op === "stroke" && o.pts.length === nf);
    expect(fills).toHaveLength(slices);
    expect(strokes).toHaveLength(slices);
    const baseY = fills.map((f) => f.pts[0]![1]);
    const x0 = fills.map((f) => f.pts[0]![0]);
    for (let i = 1; i < slices; i++) {
      // a későbbi szelet alapvonala lejjebb (nagyobb y) és balrább (közelebb) van
      expect(baseY[i]!).toBeGreaterThan(baseY[i - 1]!);
      expect(x0[i]!).toBeLessThan(x0[i - 1]!);
    }
    // a takarás kitöltéses: minden szelet a háttérszínnel töltődik, a vonala előtt
    expect(fills.every((f) => f.style === DARK["--surface-0"])).toBe(true);
    const firstStroke = ops.indexOf(strokes[0]!);
    expect(ops.indexOf(fills[0]!)).toBeLessThan(firstStroke);
    // a mélység legalább a rajzterület negyede mindkét irányban (800 × 400-as vászon)
    expect(x0[0]! - x0[slices - 1]!).toBeGreaterThan((800 - 62) * 0.25);
    expect(baseY[slices - 1]! - baseY[0]!).toBeGreaterThan((400 - 42) * 0.25);
  });

  it("a szín az időt mutatja: az első szelet sárga, a középső piros, az utolsó kék (sötét készlet)", () => {
    render();
    const strokes = ops.filter((o) => o.op === "stroke" && o.pts.length === nf).map((o) => o.style);
    expect(strokes[0]).toBe(DARK["--series-6"]);
    expect(strokes[slices - 1]).toBe(DARK["--series-1"]);
    const tokens = DARK as Record<string, string>;
    for (let s = 0; s < slices; s++) {
      expect(strokes[s]).toBe(resolvePaint(tokens, 2, { ramp: CSD_TIME_RAMP, t: s / (slices - 1) }, "?"));
    }
    expect(resolvePaint(tokens, 0, { ramp: CSD_TIME_RAMP, t: 0.5 }, "?")).toBe(DARK["--series-red"]);
    // a jelmagyarázat mintája ugyanazt a skálát adja CSS-ben
    const first = q("room-csd-canvas-legend-s0")?.querySelector("line");
    expect(first?.getAttribute("stroke")).toBe("var(--series-6)");
  });
});

describe("B5: a Frekvenciamenet csatornaszínei", () => {
  const F = [20, 100, 1000, 10000, 20000];
  const result = {
    type: "measurement_result",
    channel: "both",
    freqs: F,
    measured_dbs: [0, 1, 0, -1, -3],
    measured_left_dbs: [0, 1, 0, -1, -3],
    measured_right_dbs: [1, 2, 1, 0, -2],
    target_dbs: [0, 0, 0, -1, -2],
    bands_left: [],
    bands_right: [],
  } as unknown as MeasurementResultMessage;

  it("bal kék, jobb piros (`--series-red`, nem a `--danger`), cél sárga; vásznon és a jelmagyarázatban is", () => {
    act(() => root.render(<RoomCurveCanvas result={result} eqMode="split" />));
    const swatch = (id: string) => q(`room-curve-canvas-legend-${id}`)?.querySelector("line")?.getAttribute("stroke");
    expect(swatch("measured-l")).toBe("var(--series-1)");
    expect(swatch("measured-r")).toBe(`var(${SERIES_RED})`);
    expect(swatch("target")).toBe("var(--series-6)");
    expect(swatch("corrected-r")).toBe(`var(${SERIES_RED})`);
    const curveStyles = new Set(ops.filter((o) => o.op === "stroke" && o.pts.length === F.length).map((o) => o.style));
    expect(curveStyles).toEqual(new Set([DARK["--series-1"], DARK["--series-red"], DARK["--series-6"]]));
  });
});

describe("B5: a színskála segédfüggvényei", () => {
  it("a CSS-keverés és a vászon keverése ugyanazt a pontot adja", () => {
    expect(paintCss(0, { ramp: CSD_TIME_RAMP, t: 0 })).toBe("var(--series-6)");
    expect(paintCss(0, { ramp: CSD_TIME_RAMP, t: 1 })).toBe("var(--series-1)");
    expect(paintCss(0, { ramp: CSD_TIME_RAMP, t: 0.25 })).toBe(
      "color-mix(in srgb, var(--series-6) 50.0%, var(--series-red))"
    );
    expect(mixHex("#000000", "#ffffff", 0.5)).toBe("#808080");
    expect(paintCss(4)).toBe("var(--series-5)");
  });
});
