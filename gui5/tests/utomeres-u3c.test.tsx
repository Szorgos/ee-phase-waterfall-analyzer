/**
 * U3c: az ellenőrző görbe a Frekvenciamenet grafikonon (valódi `MeasureStage`, `RoomCurveCanvas`, `MeasureChart`).
 *  - új `verified` fajta: hosszú szaggatás (16–4), csatornaszín; a vásznon is ezzel a mintával rajzol;
 *  - a „Korrigált (számolt)” felirat, és ellenőrzés mellett alapból rejtett (a jelölőnégyzettel bekapcsolható);
 *  - osztott módban L/R ellenőrző görbe, ha a motor küldi; különben az átlag, és a felirat ezt mondja;
 *  - a simítás-szabály: ellenőrző görbe mellett minden görbe a korrekció simításával, a választó tiltott, igaz felirat;
 *  - az export (szöveg) az ellenőrző oszlopot, a simítást és a kört / pontszámot is kiírja.
 * A motor görbéi a `tests/fixtures/room-smoothing-cpp.json` C++ referenciaadatából (r240 rács).
 */
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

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

const textDownloads: { name: string; content: string }[] = [];
vi.mock("@/dsp/presets", async (orig) => {
  const real = await orig<typeof import("@/dsp/presets")>();
  return { ...real, triggerTextDownload: (name: string, content: string) => textDownloads.push({ name, content }) };
});

import { readCursorPrefs, useChartPrefs } from "@/components/chart/chartPrefs";
import { hasRoomVerifyCurve, RoomCurveCanvas } from "@/components/dialogs/RoomCurveCanvas";
import { smoothSpectrum, smoothingToFraction } from "@/dsp/roomSmoothing";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { SERIES_CAP, SERIES_DASH, SERIES_WIDTH } from "@/theme/chartSeries";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { useMeasureStore } from "@/views/measure/measureStore";
import { loadI18nAndRo, resetMeasure } from "./measureHarness";

interface CppGrid {
  f: number[];
  db: number[];
  smoothed: Record<string, number[]>;
}
const cppRef = JSON.parse(
  fs.readFileSync(path.resolve(process.cwd(), "tests/fixtures/room-smoothing-cpp.json"), "utf8")
) as { r240: CppGrid };
const F = cppRef.r240.f;
const RAW = cppRef.r240.db;
const SM6 = cppRef.r240.smoothed["6"]!;
const tt = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);
const clean = (s: string) => s.replace(/^\s*[●•]\s*/, "");

interface DrawCall {
  canvas: HTMLCanvasElement;
  op: string;
  args: unknown[];
}
let drawCalls: DrawCall[] = [];
function fakeContext(canvas: HTMLCanvasElement) {
  const state: Record<string, unknown> = {};
  return new Proxy(state, {
    get(target, prop: string) {
      if (prop in target) return target[prop];
      return (...args: unknown[]) => {
        drawCalls.push({ canvas, op: prop, args });
        return prop === "measureText" ? { width: String(args[0]).length * 6 } : undefined;
      };
    },
  });
}
/** A vásznon beállított szaggatási minták (a fő vászon minden görbéjénél egy `setLineDash`). */
const dashes = () => drawCalls.filter((c) => c.op === "setLineDash").map((c) => JSON.stringify(c.args[0]));

const q = <E extends Element = HTMLElement>(id: string) => document.querySelector<E & HTMLElement>(`[data-testid="${id}"]`);

/** Szöveges export: megjegyzéssorok, a fejléc oszlopnevei és az adatsorok. */
function clickExport(): { comments: string[]; cols: string[]; rows: number[][] } {
  textDownloads.length = 0;
  act(() => q("room-curve-canvas-export")!.click());
  expect(textDownloads.length).toBe(1);
  const lines = textDownloads[0]!.content.trim().split("\n");
  const comments = lines.filter((l) => l.startsWith("#"));
  const head = comments[comments.length - 1]!.split("\t");
  const rows = lines.filter((l) => !l.startsWith("#")).map((l) => l.split("\t").map((s) => (s === "nan" ? NaN : Number(s))));
  return { comments, cols: head, rows };
}
const colIndex = (cols: string[], label: string) => cols.findIndex((c) => c.startsWith(`${label} – `));
const maxDiff = (rows: number[][], col: number, ref: readonly number[]) =>
  Math.max(...rows.map((r, i) => Math.abs(r[col]! - ref[i]!)));

const VERIFY = SM6.map((v) => v + 1.5);

function makeResult(over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  return {
    type: "measurement_result",
    channel: "left",
    snr_db: 42,
    peak_db: -6,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 40,
    point_count: 2,
    points: [
      { id: 1, snr_db: 42, peak_db: -6, channel: "left", has_ir: true },
      { id: 2, snr_db: 41, peak_db: -6, channel: "left", has_ir: true },
    ],
    freqs: F,
    measured_dbs: SM6,
    measured_raw_dbs: RAW,
    target_dbs: F.map(() => 0),
    bands: [{ freq: 1000, gainDb: -4.0, q: 2.0, type: 1 }],
    verify_point_count: 3,
    verify_points: [11, 12, 13].map((id) => ({ id, snr_db: 40, peak_db: -8 })),
    verify_measured_dbs: VERIFY,
    verify_round: 2,
    ...over,
  };
}

const setResult = (result: MeasurementResultMessage, eqMode: "common" | "split" = "common") =>
  act(() =>
    useToolsStore.setState((s) => ({
      room: { ...s.room, result, points: result.points ?? [], pointCount: result.point_count, smoothing: 6, eqMode },
    }))
  );

beforeAll(loadI18nAndRo);

let host: HTMLDivElement;
let root: Root;

beforeEach(() => {
  drawCalls = [];
  sent.length = 0;
  textDownloads.length = 0;
  localStorage.clear();
  resetMeasure("response");
  useChartPrefs.setState({ hidden: {}, table: {}, zoom: {}, cursor: { ...readCursorPrefs(), bandsOn: false } });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_phase", "room_verify"] });
  useToolsStore.setState((s) => ({
    room: { ...s.room, result: null, points: [], pointCount: 0, analysis: {}, loadedFromFile: false, pointsSyncing: false, resultAt: Date.now() },
  }));
  vi.stubGlobal(
    "ResizeObserver",
    class {
      observe() {}
      disconnect() {}
    }
  );
  vi.stubGlobal("matchMedia", (query: string) => ({ matches: false, media: query, addEventListener() {}, removeEventListener() {} }));
  vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (this: HTMLCanvasElement) {
    return fakeContext(this) as unknown as CanvasRenderingContext2D;
  } as unknown as HTMLCanvasElement["getContext"]);
  vi.spyOn(Element.prototype, "getBoundingClientRect").mockReturnValue({
    x: 0, y: 0, left: 0, top: 0, right: 700, bottom: 300, width: 700, height: 300, toJSON: () => ({}),
  } as DOMRect);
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

describe("U3c: az ellenőrző görbe a Frekvenciamenet grafikonon", () => {
  it("új fajta: hosszú szaggatás (16–4), 2,5 px, egyedi minta", () => {
    expect(SERIES_DASH.verified).toEqual([16, 4]);
    expect(SERIES_WIDTH.verified).toBe(2.5);
    expect(SERIES_CAP.verified).toBe("butt");
    const all = Object.values(SERIES_DASH).map((d) => d.join(","));
    expect(new Set(all).size).toBe(all.length);
  });

  it("jelmagyarázat és vászon: az ellenőrző görbe hosszú szaggatással, csatornaszínnel; a számolt görbe alapból rejtett", () => {
    setResult(makeResult());
    act(() => root.render(<MeasureStage />));
    const v = q("room-curve-canvas-legend-verified");
    expect(v?.textContent).toContain(tt("verify.legendRound", { round: 2 }));
    expect(v?.querySelector("svg")?.dataset.kind).toBe("verified");
    const line = v!.querySelector("line")!;
    expect(line.getAttribute("stroke")).toBe("var(--series-1)");
    expect(line.getAttribute("stroke-dasharray")).toBe("16 4");
    // A nyers görbe folytonos marad (a fajtát a minta mutatja)
    expect(q("room-curve-canvas-legend-measured")?.querySelector("svg")?.dataset.kind).toBe("measured");

    // „Korrigált (számolt)”: felirat, és ellenőrzés mellett alapból rejtett
    const c = q("room-curve-canvas-legend-corrected");
    expect(c?.textContent).toContain(clean(tt("rw.legendCorrected")));
    expect(clean(tt("rw.legendCorrected"))).toBe("Korrigált (számolt)");
    expect((q("room-curve-canvas-toggle-corrected") as HTMLInputElement).checked).toBe(false);
    expect((q("room-curve-canvas-toggle-verified") as HTMLInputElement).checked).toBe(true);

    // A vászon: van hosszú szaggatású görbe, a sűrű pontos (számolt) nincs kirajzolva
    expect(dashes()).toContain(JSON.stringify(SERIES_DASH.verified));
    expect(dashes()).not.toContain(JSON.stringify(SERIES_DASH.corrected));

    // Bekapcsolva megjelenik, és a kapcsolás megmarad
    drawCalls = [];
    act(() => q("room-curve-canvas-toggle-corrected")!.click());
    expect((q("room-curve-canvas-toggle-corrected") as HTMLInputElement).checked).toBe(true);
    expect(dashes()).toContain(JSON.stringify(SERIES_DASH.corrected));
  });

  it("ellenőrző pont nélkül nincs ellenőrző görbe, és a számolt görbe a régi módon látszik", () => {
    const r = makeResult({ verify_point_count: undefined, verify_points: undefined, verify_measured_dbs: undefined, verify_round: undefined });
    expect(hasRoomVerifyCurve(r)).toBe(false);
    setResult(r);
    act(() => root.render(<MeasureStage />));
    expect(q("room-curve-canvas-legend-verified")).toBeNull();
    expect((q("room-curve-canvas-toggle-corrected") as HTMLInputElement).checked).toBe(true);
    expect(dashes()).not.toContain(JSON.stringify(SERIES_DASH.verified));
  });

  it("osztott mód: L/R ellenőrző görbe a motor csatornánkénti görbéjéből, bal kék, jobb piros", () => {
    const L = SM6.map((v) => v + 1);
    const R = SM6.map((v) => v - 1);
    const r = makeResult({
      channel: "both",
      measured_left_dbs: SM6,
      measured_right_dbs: SM6,
      measured_raw_left_dbs: RAW,
      measured_raw_right_dbs: RAW,
      bands_left: [{ freq: 1000, gainDb: -3, q: 2, type: 1 }],
      bands_right: [{ freq: 1000, gainDb: -2, q: 2, type: 1 }],
      verify_measured_left_dbs: L,
      verify_measured_right_dbs: R,
    });
    act(() => root.render(<RoomCurveCanvas result={r} eqMode="split" />));
    const l = q("room-curve-canvas-legend-verified-l")!;
    const rr = q("room-curve-canvas-legend-verified-r")!;
    expect(l.textContent).toContain(tt("verify.legendLRound", { round: 2 }));
    expect(rr.textContent).toContain(tt("verify.legendRRound", { round: 2 }));
    expect(l.querySelector("line")!.getAttribute("stroke")).toBe("var(--series-1)");
    expect(rr.querySelector("line")!.getAttribute("stroke")).toBe("var(--series-red)");
    expect(rr.querySelector("svg")!.dataset.kind).toBe("verified");
    expect(q("room-curve-canvas-legend-verified")).toBeNull();
    // 7 görbe: az R20 szerint 2 × 3 sor, a 7. a „Még 1 görbe” mögött
    expect(q("room-curve-canvas-legend-more")?.textContent).toBe(tt("chart.more", { n: 1 }));
    act(() => q("room-curve-canvas-legend-more")!.click());
    // Mindkét számolt görbe rejtett
    expect((q("room-curve-canvas-toggle-corrected-l") as HTMLInputElement).checked).toBe(false);
    expect((q("room-curve-canvas-toggle-corrected-r") as HTMLInputElement).checked).toBe(false);
    expect(clean(tt("rw.legendCorrectedR"))).toBe("Korrigált (számolt, Jobb)");
  });

  it("osztott mód csatornánkénti ellenőrző görbe nélkül: az átlag, és a felirat ezt mondja", () => {
    const r = makeResult({
      channel: "both",
      measured_left_dbs: SM6,
      measured_right_dbs: SM6,
      bands_left: [{ freq: 1000, gainDb: -3, q: 2, type: 1 }],
      bands_right: [{ freq: 1000, gainDb: -2, q: 2, type: 1 }],
      verify_round: undefined,
    });
    act(() => root.render(<RoomCurveCanvas result={r} eqMode="split" />));
    expect(q("room-curve-canvas-legend-verified")?.textContent).toContain(tt("verify.legendAvg"));
    expect(q("room-curve-canvas-legend-verified-l")).toBeNull();
  });

  it("simítás-szabály: ellenőrzés mellett a választó tiltott, a felirat igaz, és a nyers görbe a korrekció simításával megy", () => {
    // A megjelenítési 1/3 itt érdemben mást adna, mint a korrekció 1/6-a (különben a teszt nem különböztetne)
    const sm3 = smoothSpectrum(F, RAW, smoothingToFraction("3"));
    expect(Math.max(...sm3.map((v, i) => Math.abs((v ?? 0) - SM6[i]!)))).toBeGreaterThan(0.2);

    useMeasureStore.getState().setPref("displaySmoothing", "3");
    setResult(makeResult());
    act(() => root.render(<MeasureStage />));
    expect((q("meas-smooth-3") as HTMLButtonElement).disabled).toBe(true);
    expect(q("meas-smooth-reason")?.textContent).toBe(tt("verify.smoothFixed", { s: tt("verify.smoothOct", { d: 6 }) }));
    expect(q("meas-smooth-reason")?.textContent).toBe("Az összevetés a korrekció simításával látszik (1/6 okt.).");

    const exp = clickExport();
    const mi = colIndex(exp.cols, clean(tt("rw.legendMeasured")));
    const vi_ = colIndex(exp.cols, tt("verify.legendRound", { round: 2 }));
    expect(mi).toBeGreaterThan(0);
    expect(vi_).toBeGreaterThan(0);
    expect(maxDiff(exp.rows, mi, SM6)).toBeLessThanOrEqual(0.001);
    expect(maxDiff(exp.rows, vi_, VERIFY)).toBeLessThanOrEqual(0.001);
    // A rejtett számolt görbe nem kerül az exportba
    expect(colIndex(exp.cols, clean(tt("rw.legendCorrected")))).toBe(-1);
    // Lábléc: a korrekció simítása és a kör / pontszám
    expect(exp.comments[0]).toBe(
      `# ${tt("verify.exportSmoothing", { s: tt("verify.smoothOct", { d: 6 }) })} · ${tt("verify.exportNoteRound", { round: 2, n: 3 })}`
    );
    expect(exp.comments[0]).toContain("Ellenőrző mérés: 2. kör, 3 pont");
    expect(sent.length).toBe(0);
  });

  it("változó korrekciós simításnál a felirat „Változó”; ellenőrzés nélkül a választó a régi módon működik", () => {
    setResult(makeResult());
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, smoothing: "var" } })));
    act(() => root.render(<MeasureStage />));
    expect(q("meas-smooth-reason")?.textContent).toBe(tt("verify.smoothFixed", { s: tt("meas.smooth.var") }));

    setResult(makeResult({ verify_point_count: 0, verify_measured_dbs: undefined }));
    expect((q("meas-smooth-3") as HTMLButtonElement).disabled).toBe(false);
    expect(q("meas-smooth-reason")).toBeNull();
  });
});
