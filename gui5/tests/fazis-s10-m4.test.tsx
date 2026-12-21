/**
 * S10-M4 javítás (a tulajdonos döntése: „Vissza a 30–300 Hz-hez (Javasolt)”): a fázissimítás sávja a felületen
 * mindig 30 Hz-től indul, az `excess_common` sáv alsó határától (itt 50 Hz; a felület 2026-12-21 óta 20 Hz-et kér)
 * függetlenül. A motor VALÓDI kimenete
 * az élő álszoba-mérésből (`fixtures/excess-common-alszoba-m4.json`: 5 pont, közös mindentáteresztő tagok 45 és
 * 150 Hz-en, javítható völgy 50–196 Hz).
 *  - a valódi nézet (`MeasureStage`) a segédvonalat 30 Hz-től húzza, a 30–50 Hz közti mért csúcs magasságában;
 *  - a valódi panel (`MeasureInspector`): az álszoba három tiszta beállítása nem jelez, a púppá töltött völgy jelez,
 *    a sáv alji szakasz nem jelez túllógást;
 *  - a nézet és a panel ugyanabból a függvényből veszi a sávot.
 */
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisExcessCommonResult, ClientMessage, MeasurementPointSummary } from "@/ws/protocol";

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

import { PAD } from "@/components/chart/MeasureChart";
import { readCursorPrefs, useChartPrefs } from "@/components/chart/chartPrefs";
import { EXCESS_COMMON_CAP, excessCommonKey, excessCommonRequest, type ExcessCommonEntry } from "@/dsp/excessCommon";
import { helperLineMs, PHASE_SMOOTH_CAP, psViewBand, type PhaseSmoothSection } from "@/dsp/phaseSmooth";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { useMeasureStore } from "@/views/measure/measureStore";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { loadI18nAndRo, resetMeasure } from "./measureHarness";

const RES = JSON.parse(
  fs.readFileSync(path.resolve(__dirname, "fixtures/excess-common-alszoba-m4.json"), "utf8")
) as AnalysisExcessCommonResult;

/** A mért csúcs egy frekvenciasávban (független számolás a fixtúrán). */
function peakIn(lo: number, hi: number): { f: number; v: number } {
  let best = { f: NaN, v: -Infinity };
  RES.freq.forEach((f, i) => {
    const v = RES.excess_gd_ms[i];
    if (f >= lo && f <= hi && typeof v === "number" && v > best.v) best = { f, v };
  });
  return best;
}

interface DrawCall {
  canvas: HTMLCanvasElement;
  op: string;
  args: unknown[];
}
let calls: DrawCall[] = [];
function fakeContext(canvas: HTMLCanvasElement) {
  const st: Record<string, unknown> = { globalAlpha: 1 };
  return new Proxy(st, {
    get(target, prop: string) {
      if (prop in target) return target[prop];
      return (...args: unknown[]) => {
        calls.push({ canvas, op: prop, args });
        return prop === "measureText" ? { width: String(args[0]).length * 6 } : undefined;
      };
    },
    set(target, prop: string, v) {
      target[prop] = v;
      return true;
    },
  });
}

const W = 700;
const H = 300;
const DOMAIN: [number, number] = [10, 20000];
const xOf = (f: number) => PAD.l + (Math.log10(f / DOMAIN[0]) / Math.log10(DOMAIN[1] / DOMAIN[0])) * (W - PAD.l - PAD.r);
const byTestId = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);

let host: HTMLDivElement;
let root: Root;

function putResult() {
  const ids = RES.point_ids;
  const request = excessCommonRequest("left", ids, 500);
  // A felület valódi kérése ma 20 Hz (2026-12-21). Ez a fixtúra még az 50 Hz-es kéréssel készült: a sávot a válasz
  // params.band_lo-ja (50) adja, a simítás sávja ettől függetlenül 30 Hz-től indul.
  expect(request.bandLoHz).toBe(20);
  expect(RES.params?.band_lo).toBe(50);
  const entry: ExcessCommonEntry = { req: "x", request, status: "ok", result: { ...RES, channel: "left" }, error: null, at: Date.now() };
  act(() =>
    useToolsStore.setState((s) => ({
      room: {
        ...s.room,
        points: ids.map((id): MeasurementPointSummary => ({ id, snr_db: 40, peak_db: -6, channel: "left", has_ir: true })),
        pointCount: ids.length,
        loadedFromFile: false,
        pointsSyncing: false,
        excessCommon: { [excessCommonKey(request)]: entry },
      },
    }))
  );
}

function setSections(sections: PhaseSmoothSection[]) {
  act(() => useDspStore.setState({ phaseSmooth: { enabled: true, sections, blocked: null }, phaseSmoothDraft: null }));
}

beforeAll(loadI18nAndRo);

beforeEach(() => {
  calls = [];
  sent.length = 0;
  localStorage.clear();
  resetMeasure("excess_common");
  useMeasureStore.setState({ commonMode: "gd", commonBandHi: 500, settingsOpen: false, helpOpen: false });
  useChartPrefs.setState({ hidden: {}, table: {}, zoom: {}, cursor: { ...readCursorPrefs(), bandsOn: false } });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useDspStore.setState({
    caps: ["library", "room_analysis", "room_phase", EXCESS_COMMON_CAP, PHASE_SMOOTH_CAP],
    phaseSmooth: { enabled: false, sections: [], blocked: null },
    phaseSmoothDraft: null,
    editZone: 0,
  });
  useSystemStore.setState({ activeModal: null });
  useToolsStore.setState((s) => ({ room: { ...s.room, result: null, analysis: {}, excessCommon: {}, sweepRunning: false } }));
  vi.stubGlobal("ResizeObserver", class { observe() {} disconnect() {} });
  vi.stubGlobal("matchMedia", (query: string) => ({ matches: false, media: query, addEventListener() {}, removeEventListener() {} }));
  vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (this: HTMLCanvasElement) {
    return fakeContext(this) as unknown as CanvasRenderingContext2D;
  } as unknown as HTMLCanvasElement["getContext"]);
  vi.spyOn(Element.prototype, "getBoundingClientRect").mockReturnValue({
    x: 0, y: 0, left: 0, top: 0, right: W, bottom: H, width: W, height: H, toJSON: () => ({}),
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

describe("S10-M4: a fázissimítás sávja 30 Hz-től (valódi álszoba-mérés)", () => {
  it("a fixtúra a várt: javítható völgy 50 Hz-től, a mért csúcs 30 és 50 Hz között", () => {
    expect(RES.correctable[0]![0]).toBeCloseTo(50.03, 1);
    const lo = peakIn(30, 300);
    expect(lo.f).toBeGreaterThan(30);
    expect(lo.f).toBeLessThan(50);
    // Az 50–300 Hz-es sáv csúcsa maga a völgy széle (50,03 Hz): a javítás előtt a szabály a szélt mérte önmagához
    const hi = peakIn(50, 300);
    expect(hi.f).toBeCloseTo(50.03, 1);
    expect(lo.v).toBeGreaterThan(hi.v + 0.5);
  });

  it("a közös sáv: alja mindig 30 Hz, teteje a kérés felső határára vágott 300 Hz", () => {
    expect(psViewBand(500)).toEqual([30, 300]);
    expect(psViewBand(200)).toEqual([30, 200]);
    expect(helperLineMs(RES, psViewBand(500))).toBe(peakIn(30, 300).v);
  });

  it("a valódi nézet: a segédvonal 30 Hz-től, a 30–50 Hz közti mért csúcs magasságában", () => {
    putResult();
    setSections([{ f0: 165, q: 2 }]);
    act(() => root.render(<MeasureStage />));
    const cv = byTestId("common-main-canvas");
    const label = calls.find((c) => c.canvas === cv && c.op === "fillText" && c.args[0] === translate("hu", "phase.smooth.helper"));
    expect(label, "a segédvonal felirata").toBeTruthy();
    // A felirat a vonal bal végénél (x0 + 4): a vonal 30 Hz-től indul, nem 50 Hz-től
    expect(label!.args[1] as number).toBeCloseTo(xOf(30) + 4, 6);
    expect(Math.abs((label!.args[1] as number) - (xOf(50) + 4))).toBeGreaterThan(5);
  });

  it("a valódi panel: az álszoba három tiszta beállítása nem jelez", () => {
    putResult();
    for (const secs of [[{ f0: 165, q: 2 }], [{ f0: 170, q: 2 }], [{ f0: 195, q: 3 }]]) {
      setSections(secs);
      act(() => root.render(<MeasureInspector />));
      expect(byTestId("ps-panel"), JSON.stringify(secs)).toBeTruthy();
      expect(byTestId("ps-warn-over_helper"), JSON.stringify(secs)).toBeNull();
      expect(byTestId("ps-warnings"), JSON.stringify(secs)).toBeNull();
    }
  });

  it("a valódi panel: a púppá töltött völgy jelez, a sáv alji szakasz nem jelez túllógást", () => {
    putResult();
    setSections([{ f0: 65, q: 2 }]);
    act(() => root.render(<MeasureInspector />));
    expect(byTestId("ps-warn-over_helper")?.textContent).toContain(translate("hu", "phase.smooth.warn.overHelper"));
    setSections([{ f0: 35, q: 0.7 }]);
    act(() => root.render(<MeasureInspector />));
    expect(byTestId("ps-panel")).toBeTruthy();
    expect(byTestId("ps-warn-over_helper")).toBeNull();
  });
});
