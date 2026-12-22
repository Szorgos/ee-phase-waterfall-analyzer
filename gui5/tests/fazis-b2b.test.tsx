/**
 * B2b: a „Közös fázis” nézet és grafikonja (valódi `MeasureStage` → `CommonPhaseBody` → `MeasureChart`), a motor
 * VALÓDI `excess_common` kimenetén (`fixtures/excess-common-b1.json`, a B2a generátorából). Rögzítő vászon: minden
 * rajzhívás a hívás pillanatában érvényes kitöltés- és vonalstílussal együtt kerül a naplóba.
 *  - a javítható sáv kitöltése pontosan a motor `correctable` listája (nem a felület becslése, nem a `raw`);
 *  - a közös görbe pontozott (többlet) és csatornaszínű (bal kék, jobb piros);
 *  - a szórássáv `excess_deg ± spread_deg` (nem ± r);
 *  - az egyezés küszöbvonala 500 Hz-nél lép (0,90 → 0,95);
 *  - a sávcsík feliratai, a kurzor állapotsora („a N. pont nélkül nem áll meg”, sorszámmal, nem „hibás”);
 *  - régi motornál nincs fül; az állapotok 0, 2, 3 és 5 pontnál; az export első sora.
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

const textDownloads: { name: string; content: string }[] = [];
vi.mock("@/dsp/presets", async (orig) => {
  const real = await orig<typeof import("@/dsp/presets")>();
  return { ...real, triggerTextDownload: (name: string, content: string) => textDownloads.push({ name, content }) };
});

import { readCursorPrefs, useChartPrefs } from "@/components/chart/chartPrefs";
import { PAD } from "@/components/chart/MeasureChart";
import {
  classifyExcessCommon,
  EXCESS_COMMON_CAP,
  excessBandList,
  excessCommonKey,
  excessCommonRequest,
  type ExcessCommonEntry,
} from "@/dsp/excessCommon";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { SERIES_DASH } from "@/theme/chartSeries";
import { commonSeries, commonYRange, stripSegments } from "@/views/measure/CommonPhaseView";
import { cursorStatusText } from "@/views/measure/excessCommonText";
import { useMeasureStore } from "@/views/measure/measureStore";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { MeasureToolbar } from "@/views/measure/MeasureToolbar";
import { loadI18nAndRo, resetMeasure } from "./measureHarness";

type Case = "b13a" | "b13b" | "b13c" | "b14" | "b15" | "b15hi";
const FX = JSON.parse(fs.readFileSync(path.resolve(__dirname, "fixtures/excess-common-b1.json"), "utf8")) as Record<
  Case,
  AnalysisExcessCommonResult
>;
const tt = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);

// A téma tokenjei: egyedi értékek, hogy a rajzhívás stílusából látsszon, melyik réteg rajzolt
const TOKENS: Record<string, string> = {
  "--surface-0": "#000001",
  "--border": "#000002",
  "--ink-subtle": "#000003",
  "--ink": "#000004",
  "--accent": "#a00001",
  "--accent-soft": "#a00002",
  "--warn": "#a00003",
  "--warn-text": "#a00004",
  "--ink-muted": "#a00005",
  "--series-1": "#b00001",
  "--series-red": "#b00002",
};

interface DrawCall {
  canvas: HTMLCanvasElement;
  op: string;
  args: unknown[];
  fill: unknown;
  stroke: unknown;
  alpha: unknown;
  dash: unknown;
}
let calls: DrawCall[] = [];
function fakeContext(canvas: HTMLCanvasElement) {
  const st: Record<string, unknown> = { globalAlpha: 1, dash: [] };
  return new Proxy(st, {
    get(target, prop: string) {
      if (prop in target && prop !== "dash") return target[prop];
      return (...args: unknown[]) => {
        if (prop === "setLineDash") target.dash = args[0];
        calls.push({
          canvas,
          op: prop,
          args,
          fill: target.fillStyle,
          stroke: target.strokeStyle,
          alpha: target.globalAlpha,
          dash: target.dash,
        });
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
const plotW = W - PAD.l - PAD.r;
const xOf = (f: number) => PAD.l + (Math.log10(f / DOMAIN[0]) / Math.log10(DOMAIN[1] / DOMAIN[0])) * plotW;
const byTestId = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);
const canvasCalls = (id: string) => {
  const cv = byTestId(id);
  return calls.filter((c) => c.canvas === cv);
};

function pts(ids: number[], over: Partial<MeasurementPointSummary> = {}): MeasurementPointSummary[] {
  return ids.map((id) => ({ id, snr_db: 40, peak_db: -6, channel: "left", has_ir: true, ...over }));
}

/** Kész bejegyzés a tárolóban a megadott pontokra (a motor válaszaként a fixtúra). */
function putResult(res: AnalysisExcessCommonResult, ids: number[], channel: "left" | "right" = "left") {
  const request = excessCommonRequest(channel, ids, 500);
  const entry: ExcessCommonEntry = { req: "x1", request, status: "ok", result: { ...res, channel }, error: null, at: Date.now() };
  act(() =>
    useToolsStore.setState((s) => ({ room: { ...s.room, excessCommon: { ...s.room.excessCommon, [excessCommonKey(request)]: entry } } }))
  );
}

function setPoints(points: MeasurementPointSummary[], loadedFromFile = false) {
  act(() =>
    useToolsStore.setState((s) => ({
      room: { ...s.room, points, pointCount: points.length, loadedFromFile, pointsSyncing: false },
    }))
  );
}

beforeAll(loadI18nAndRo);

let host: HTMLDivElement;
let root: Root;
const render = () => act(() => root.render(<MeasureStage />));

beforeEach(() => {
  calls = [];
  sent.length = 0;
  textDownloads.length = 0;
  localStorage.clear();
  resetMeasure("excess_common");
  useChartPrefs.setState({ hidden: {}, table: {}, zoom: {}, cursor: { ...readCursorPrefs(), bandsOn: false } });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_phase", EXCESS_COMMON_CAP] });
  useToolsStore.setState((s) => ({
    room: { ...s.room, result: null, points: [], pointCount: 0, analysis: {}, excessCommon: {}, loadedFromFile: false, pointsSyncing: false },
  }));
  for (const [k, v] of Object.entries(TOKENS)) document.documentElement.style.setProperty(k, v);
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

describe("B2b: a grafikon rétegei a motor valódi kimenetén", () => {
  it("a jsdom a téma tokenjeit adja (a stílusos ellenőrzések előfeltétele)", () => {
    expect(getComputedStyle(document.documentElement).getPropertyValue("--accent-soft").trim()).toBe(TOKENS["--accent-soft"]);
  });

  it("a javítható sáv kitöltése pontosan a motor `correctable` listája (B1.3a: két sáv; a `raw` nem)", () => {
    const res = FX.b13a;
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    render();
    const fills = canvasCalls("common-main-canvas").filter((c) => c.op === "fillRect" && c.fill === TOKENS["--accent-soft"]);
    expect(fills.length).toBe(res.correctable.length);
    res.correctable.forEach(([lo, hi], i) => {
      const [x, , w] = fills[i]!.args as number[];
      expect(x).toBeCloseTo(xOf(lo), 6);
      expect(x + w).toBeCloseTo(xOf(hi), 6);
    });
    // A `raw_correctable` 238 Hz-ig ér: a kitöltés jobb széle nem ott van
    const rawHi = res.raw_correctable![res.raw_correctable!.length - 1]![1];
    expect(Math.abs(xOf(rawHi) - xOf(res.correctable[1]![1]))).toBeGreaterThan(0.1);
    // Az egyezés grafikonján ugyanazok a sávok
    const rFills = canvasCalls("common-r-canvas").filter((c) => c.op === "fillRect" && c.fill === TOKENS["--accent-soft"]);
    expect(rFills.map((c) => (c.args as number[])[0]!.toFixed(3))).toEqual(res.correctable.map(([lo]) => xOf(lo).toFixed(3)));
  });

  it("a közös görbe pontozott (többlet) és csatornaszínű: bal kék, jobb piros", () => {
    for (const ch of ["left", "right"] as const) {
      calls = [];
      act(() => useMeasureStore.setState({ channel: ch }));
      act(() => useToolsStore.setState((s) => ({ room: { ...s.room, excessCommon: {}, result: null } })));
      const res = FX.b14;
      setPoints(pts(res.point_ids));
      putResult(res, res.point_ids, ch);
      render();
      const color = ch === "left" ? TOKENS["--series-1"] : TOKENS["--series-red"];
      const strokes = canvasCalls("common-main-canvas").filter((c) => c.op === "stroke" && c.stroke === color);
      expect(strokes.length, ch).toBeGreaterThan(0);
      expect(strokes.every((c) => JSON.stringify(c.dash) === JSON.stringify(SERIES_DASH.excess)), ch).toBe(true);
      const legend = byTestId("common-main-canvas-legend-common");
      expect(legend?.querySelector("svg")?.dataset.kind).toBe("excess");
      expect(legend?.querySelector("line")?.getAttribute("stroke")).toBe(ch === "left" ? "var(--series-1)" : "var(--series-red)");
      expect(legend?.textContent).toContain(tt("phase.common.legend.gd", { ch: tt(`room.ir.ch.${ch}`), n: 4 }));
    }
  });

  it("késleltetés módban a ±0,2 ms sáv szaggatott határvonallal és felirattal", () => {
    const res = FX.b13a;
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    render();
    const cc = canvasCalls("common-main-canvas");
    expect(cc.some((c) => c.op === "fillText" && c.args[0] === "±0,2 ms")).toBe(true);
    const range = byTestId("common-main-canvas-wrap")!.dataset.yRange!.split(",").map(Number) as [number, number];
    const plotH = H - 20 - PAD.t - PAD.b; // a sávcsík 20 px
    const yOf = (v: number) => PAD.t + ((range[1] - v) / (range[1] - range[0])) * plotH;
    const ys = cc
      .filter((c) => c.op === "moveTo" && c.stroke === TOKENS["--ink-muted"] && JSON.stringify(c.dash) === "[4,3]")
      .map((c) => (c.args as number[])[1]!);
    expect(ys).toContain(Math.round(yOf(0.2)) + 0.5);
    expect(ys).toContain(Math.round(yOf(-0.2)) + 0.5);
  });

  it("fázis módban a szórássáv `excess_deg ± spread_deg` (a görbe színével, 14 %), és saját jelmagyarázat-sora van", () => {
    const res = FX.b13a;
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    act(() => useMeasureStore.setState({ commonMode: "phase" }));
    render();
    const range = byTestId("common-main-canvas-wrap")!.dataset.yRange!.split(",").map(Number) as [number, number];
    const plotH = H - 20 - PAD.t - PAD.b;
    const pxPerDeg = plotH / (range[1] - range[0]);
    const xIndex = new Map(res.freq.map((f, i) => [xOf(f).toFixed(4), i]));
    // A kitöltött sokszögek: moveTo/lineTo pontjai a `fill` hívásig (a sáv alfájával)
    const cc = canvasCalls("common-main-canvas");
    let poly: number[][] = [];
    let checked = 0;
    for (const c of cc) {
      if (c.op === "beginPath") poly = [];
      else if ((c.op === "moveTo" || c.op === "lineTo") && c.alpha === 0.14) poly.push(c.args as number[]);
      else if (c.op === "fill" && c.alpha === 0.14 && c.fill === TOKENS["--series-1"]) {
        const n = poly.length / 2;
        for (let k = 0; k < n; k++) {
          const up = poly[k]!;
          const down = poly[poly.length - 1 - k]!;
          const j = xIndex.get(up[0]!.toFixed(4));
          expect(j).toBeDefined();
          const c0 = res.excess_deg[j!]!;
          const s = res.spread_deg[j!]!;
          // Javítás (2026-12-21): a sáv csak ott rajzolódik, ahol mindkét széle a tengelyen belül van (nincs szélre lapítás)
          expect(c0 + s).toBeLessThanOrEqual(range[1]);
          expect(c0 - s).toBeGreaterThanOrEqual(range[0]);
          expect(down[0]).toBeCloseTo(up[0]!, 9);
          expect((down[1]! - up[1]!) / 2).toBeCloseTo(s * pxPerDeg, 6);
          checked++;
        }
      }
    }
    expect(checked).toBeGreaterThan(50);
    const spread = byTestId("common-main-canvas-legend-spread");
    expect(spread?.textContent).toContain(tt("phase.common.legend.spread"));
    expect(spread?.querySelector("svg")?.dataset.kind).toBe("area");
    // A szórás értéke előjel nélkül, ± jellel
    expect(byTestId("common-main-canvas-value-spread")?.textContent ?? "").toMatch(/^±\d|^–$/);
  });

  it("javítás: fázis módban a tengelyen kívüli pontoknál a görbe megszakad, nem fut a tengely szélén", () => {
    const res = FX.b13a;
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    act(() => useMeasureStore.setState({ commonMode: "phase" }));
    render();
    const range = byTestId("common-main-canvas-wrap")!.dataset.yRange!.split(",").map(Number) as [number, number];
    const out = res.freq.map((_, i) => i).filter((i) => {
      const v = res.excess_deg[i];
      return typeof v === "number" && (v < range[0] || v > range[1]);
    });
    // A fixtúrában van tengelyen kívüli rész (a vizsgált sávon kívül), különben a teszt semmit nem bizonyítana
    expect(out.length).toBeGreaterThan(20);
    const xIndex = new Map(res.freq.map((f, i) => [xOf(f).toFixed(4), i]));
    const drawn = canvasCalls("common-main-canvas")
      .filter(
        (c) =>
          (c.op === "moveTo" || c.op === "lineTo") &&
          c.stroke === TOKENS["--series-1"] &&
          c.alpha === 1 &&
          JSON.stringify(c.dash) === JSON.stringify(SERIES_DASH.excess)
      )
      .map((c) => xIndex.get((c.args as number[])[0]!.toFixed(4)))
      .filter((i): i is number => i !== undefined);
    expect(drawn.length).toBeGreaterThan(100);
    const outSet = new Set(out);
    expect(drawn.filter((i) => outSet.has(i))).toEqual([]);
    // Minden kirajzolt pont a tengelyen belül van
    expect(drawn.every((i) => res.excess_deg[i]! >= range[0] && res.excess_deg[i]! <= range[1])).toBe(true);
  });

  it("javítás: a `commonSeries` a tartományon kívül `null`-t ad (görbe és szórás), belül a motor értékét változatlanul", () => {
    const res = FX.b13a;
    const range = commonYRange(res, "phase", 50, 500);
    const [main, spread] = commonSeries(res, "phase", 4, tt, range);
    let nulled = 0;
    res.excess_deg.forEach((v, i) => {
      const inR = typeof v === "number" && v >= range[0] && v <= range[1];
      expect(main!.y[i], `görbe ${i}`).toBe(inR ? v : null);
      const s = res.spread_deg[i];
      const bandIn = inR && typeof s === "number" && v + s <= range[1] && v - s >= range[0];
      expect(spread!.y[i], `szórás ${i}`).toBe(bandIn ? s : null);
      if (!inR) nulled++;
    });
    expect(nulled).toBeGreaterThan(20);
    // Késleltetés módban ugyanez a saját tartományára
    const gdRange = commonYRange(res, "gd", 50, 500);
    const [gd] = commonSeries(res, "gd", 4, tt, gdRange);
    res.excess_gd_ms.forEach((v, i) =>
      expect(gd!.y[i]).toBe(typeof v === "number" && v >= gdRange[0] && v <= gdRange[1] ? v : null)
    );
  });

  it("javítás: a grafikonblokkok nem zsugorodnak a tartalmuk alá, az egyezés-vászon legalább 110 px, a sávlista a görgetett törzsben", () => {
    const res = FX.b13a;
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    render();
    for (const id of ["common-main-canvas-chart", "common-r-canvas-chart"]) {
      const cls = byTestId(id)!.className.split(/\s+/);
      expect(cls, id).toContain("min-h-min");
      expect(cls, id).not.toContain("min-h-0");
    }
    expect(byTestId("common-main-canvas-wrap")!.className.split(/\s+/)).toContain("min-h-[140px]");
    expect(byTestId("common-r-canvas-wrap")!.className.split(/\s+/)).toContain("min-h-[110px]");
    const body = byTestId("common-body")!;
    expect(body.className.split(/\s+/)).toEqual(expect.arrayContaining(["overflow-y-auto", "overflow-x-hidden"]));
    expect(body.contains(byTestId("common-bands"))).toBe(true);
    // A nyitott sávlistának nincs saját, beágyazott magasságkorlátja (a törzs görget)
    act(() => byTestId("common-bands-toggle")!.click());
    expect(byTestId("common-bands-table")!.closest('[class*="max-h-"]')).toBeNull();
  });

  it("az egyezés küszöbvonala lépcsős: 0,90 500 Hz-ig, 0,95 fölötte (a jelmagyarázatban nincs)", () => {
    const res = FX.b15hi;
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    render();
    const plotH = H - PAD.t - PAD.b;
    const yOf = (v: number) => PAD.t + (1 - v) * plotH;
    const path = canvasCalls("common-r-canvas").filter(
      (c) => (c.op === "moveTo" || c.op === "lineTo") && c.stroke === TOKENS["--ink-muted"] && JSON.stringify(c.dash) === "[4,3]"
    );
    expect(path.map((c) => c.op)).toEqual(["moveTo", "lineTo", "lineTo", "lineTo"]);
    const [p0, p1, p2, p3] = path.map((c) => c.args as number[]);
    expect(p0![1]).toBe(Math.round(yOf(0.9)) + 0.5);
    expect(p1![0]).toBeCloseTo(xOf(500), 6);
    expect(p2![0]).toBeCloseTo(xOf(500), 6);
    expect(p2![1]).toBe(Math.round(yOf(0.95)) + 0.5);
    expect(p3![1]).toBe(Math.round(yOf(0.95)) + 0.5);
    expect(canvasCalls("common-r-canvas").some((c) => c.op === "fillText" && c.args[0] === "küszöb 0,90 / 0,95")).toBe(true);
    expect(byTestId("common-r-canvas-legend")?.textContent).not.toContain("küszöb");
  });

  it("a sávcsík: szakaszok és feliratok a levezetésből (javítható, völgy, kihagyás, nem vizsgált); a vásznon a kiférők", () => {
    const res = FX.b13a;
    const segs = stripSegments(excessBandList(res, classifyExcessCommon(res)), DOMAIN, tt);
    const labels = segs.map((s) => s.label);
    expect(labels[0]).toBe("nem vizsgált");
    expect(labels[labels.length - 1]).toBe("nem vizsgált");
    expect(labels).toContain("javítható");
    expect(labels).toContain("völgy");
    expect(labels).toContain("kihagyáskor eltűnt");
    // A javítható szakaszok a motor sávjai (fél rácslépéssel kitolva)
    const corr = segs.filter((s) => s.state === "correctable");
    expect(corr.length).toBe(2);
    expect(corr[1]!.loHz).toBeLessThan(res.correctable[1]![0]);
    expect(corr[1]!.hiHz).toBeGreaterThan(res.correctable[1]![1]);
    expect(corr[1]!.hiHz).toBeLessThan(res.correctable[1]![1] * Math.pow(2, 1 / 96));

    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    render();
    const texts = canvasCalls("common-main-canvas").filter((c) => c.op === "fillText").map((c) => c.args[0]);
    expect(texts).toContain("javítható");
    expect(texts).toContain("nem vizsgált");
    // Javítható: kiemelőszínű kitöltés; nem javítható: --warn csíkozás
    const cc = canvasCalls("common-main-canvas");
    expect(cc.some((c) => c.op === "fillRect" && c.fill === TOKENS["--accent"])).toBe(true);
    expect(cc.some((c) => c.op === "stroke" && c.stroke === TOKENS["--warn"])).toBe(true);
  });

  it("a kurzor állapotsora: sorszámmal „az 1. és 2. pont nélkül nem áll meg”, soha „hibás”; völgy; nem vizsgált", () => {
    const res = FX.b13a;
    const cls = classifyExcessCommon(res);
    // A fixtúrában a 238 Hz-es rész az 1-es és 2-es azonosítójú pont nélkül nem áll meg
    const nos = (ids: readonly number[]) => ids.map((id) => ({ 1: 1, 2: 2, 3: 3, 4: 4 })[id as 1 | 2 | 3 | 4] ?? null);
    const at238 = cursorStatusText(238, res, cls, nos, tt, "hu")!;
    expect(at238).toContain("Nem javítható");
    expect(at238).toContain("az 1. és 2. pont nélkül nem áll meg");
    expect(at238).not.toMatch(/hibás/i);
    expect(cursorStatusText(95, res, cls, nos, tt, "hu")).toContain("völgy");
    expect(cursorStatusText(1000, res, cls, nos, tt, "hu")).toBe("Nem vizsgált: a vizsgált sávon kívül");
    // Sorszám a listából: ha a 2-es azonosító a lista 3. eleme, „a 3.” lesz
    const nos2 = (ids: readonly number[]) => ids.map((id) => (id === 1 ? 2 : id === 2 ? 3 : null));
    expect(cursorStatusText(238, res, cls, nos2, tt, "hu")).toContain("a 2. és 3. pont nélkül nem áll meg");

    // A grafikonon: alapból a vizsgált sáv közepén áll a kurzor, a kurzorsor az állapotot is mondja
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    render();
    expect(byTestId("common-main-canvas-cursor-x")?.textContent).toContain("Kurzor 158 Hz");
  });

  it("a sávlista: összecsukva „Sávok (n)”, nyitva a tartomány, az állapot és az ok soronként", () => {
    const res = FX.b14;
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    render();
    const list = excessBandList(res, classifyExcessCommon(res));
    expect(byTestId("common-bands-toggle")?.textContent).toBe(tt("phase.common.bands", { n: list.rows.length }));
    expect(byTestId("common-bands-table")).toBeNull();
    act(() => byTestId("common-bands-toggle")!.click());
    const rows = list.rows.map((_, i) => byTestId(`common-band-${i}`)!.textContent!);
    const loo = rows.find((r) => r.includes("egy pont kihagyásakor eltűnt"));
    expect(loo).toContain("az 1., 2. és 3. pont nélkül nem áll meg");
    expect(rows.some((r) => r.startsWith("121–206 Hz") && r.includes("Javítható"))).toBe(true);
    // A B1.4 fixtúra sávja 120–500 Hz: a felület a motor válaszának paraméterét írja ki, nem a saját alapértékét
    expect(byTestId("common-band-outside")?.textContent).toContain("120 Hz alatt, 500 Hz fölött");
  });
});

describe("B2b: a nézet útja (fül, állapotok, kérés, export)", () => {
  it("régi motornál (nincs `room_phase_common`) nincs „Közös fázis” fül, és a tárolt nézet a Frekvenciamenetre vált", () => {
    act(() => useDspStore.setState({ caps: ["library", "room_analysis", "room_phase"] }));
    setPoints(pts([1, 2, 3]));
    act(() => root.render(<><MeasureToolbar /><MeasureStage /></>));
    expect(byTestId("meas-view-excess_common")).toBeNull();
    expect(byTestId("meas-stage")?.dataset.view).toBe("response");
    act(() => useDspStore.setState({ caps: ["library", "room_analysis", "room_phase", EXCESS_COMMON_CAP] }));
    expect(byTestId("meas-view-excess_common")?.textContent).toBe("Közös fázis");
    expect(byTestId("meas-stage")?.dataset.view).toBe("excess_common");
  });

  it("0 IR-es pont: üres állapot „Új mérés…” gombbal; fájlból betöltve a magyarázat, gomb nélkül", () => {
    setPoints(pts([1, 2], { has_ir: false }));
    render();
    expect(byTestId("common-main-canvas-state")?.textContent).toContain(tt("phase.common.empty.none"));
    expect(byTestId("common-new")?.textContent).toBe(tt("phase.common.btn.new"));
    setPoints(pts([1, 2], { has_ir: false }), true);
    expect(byTestId("common-main-canvas-state")?.textContent).toContain(tt("phase.common.empty.loaded"));
    expect(byTestId("common-new")).toBeNull();
    expect(sent.length).toBe(0);
  });

  it("2 pont: „Még 1 mérés kell”, a „Mérés hozzáadása…” a meglévő pontokhoz fűz; kérés nincs", () => {
    const prepare = vi.fn();
    act(() => useToolsStore.setState({ prepareNextPoint: prepare }));
    setPoints(pts([1, 2]));
    render();
    expect(byTestId("common-main-canvas-state")?.textContent).toContain(tt("phase.common.empty.few", { n: 1 }));
    act(() => byTestId("common-add")!.click());
    expect(prepare).toHaveBeenCalledTimes(1);
    expect(sent.filter((m) => m.type === "analysis_request").length).toBe(0);
  });

  it("3 pont: magától kér (látható, IR-es pontok), számolás közben töltés, a válaszra kész grafikon", () => {
    setPoints(pts([1, 2, 3]));
    render();
    const req = sent.filter((m) => m.type === "analysis_request");
    expect(req.length).toBe(1);
    expect(req[0]).toMatchObject({ kind: "excess_common", channel: "left", point_ids: [1, 2, 3], band_lo: 20, band_hi: 500, cycles: 6 });
    expect(byTestId("common-main-canvas-state")?.dataset.state).toBe("loading");
    expect(byTestId("meas-status")?.textContent).toContain(tt("phase.common.counting", { n: 3 }));
    const r = req[0] as { req: string };
    act(() => useToolsStore.getState().ingestServerMessage({ ...FX.b13c, point_ids: [1, 2, 3], req: r.req } as never));
    expect(byTestId("common-main-canvas")).not.toBeNull();
    expect(byTestId("common-r-canvas")).not.toBeNull();
    expect(byTestId("meas-meta")?.textContent).toContain(tt("phase.common.meta", { n: 3, list: "1, 2, 3" }));
    // Újrarajzoláskor nem kér újra (gyorsítótár)
    render();
    expect(sent.filter((m) => m.type === "analysis_request").length).toBe(1);
  });

  it("5 pont, egy rejtve: 4 pontból kér, az adatsor a sorszámokat mondja; 2 láthatónál a kapcsolásra kér", () => {
    setPoints(pts([11, 12, 13, 14, 15]));
    act(() => useMeasureStore.setState({ hiddenPoints: { 14: true } }));
    render();
    const req = sent.filter((m) => m.type === "analysis_request");
    expect(req[0]).toMatchObject({ point_ids: [11, 12, 13, 15] });
    expect(byTestId("meas-meta")?.textContent).toContain(tt("phase.common.meta", { n: 4, list: "1, 2, 3, 5" }));
    act(() => useMeasureStore.setState({ hiddenPoints: { 13: true, 14: true, 15: true } }));
    expect(byTestId("common-main-canvas-state")?.textContent).toContain(tt("phase.common.empty.hidden", { need: 3, n: 2 }));
    expect(sent.filter((m) => m.type === "analysis_request").length).toBe(1);
  });

  it("hiba: a motor kódjának saját mondata és „Újra”; az UNAUTHORIZED magától nem ismétlődik", () => {
    setPoints(pts([1, 2, 3]));
    render();
    const r = sent.filter((m) => m.type === "analysis_request")[0] as { req: string };
    act(() =>
      useToolsStore.getState().ingestServerMessage({
        type: "measurement_error",
        step_id: "analysis_excess_common",
        error: "UNAUTHORIZED",
        point_id: 0,
        channel: "left",
        kind: "excess_common",
        message: "",
        req: r.req,
      } as never)
    );
    render();
    expect(byTestId("common-error")?.textContent).toContain(tt("phase.common.err.unauthorized"));
    expect(sent.filter((m) => m.type === "analysis_request").length).toBe(1);
    act(() => byTestId("common-main-canvas-retry")!.click());
    expect(sent.filter((m) => m.type === "analysis_request").length).toBe(2);
  });

  it("export: az első sor a beállítás és a kihagyás összegzése, soronként állapot és ok", () => {
    const res = FX.b13a;
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    render();
    act(() => byTestId("common-main-canvas-export")!.click());
    expect(textDownloads.length).toBe(1);
    expect(textDownloads[0]!.name).toBe("aqulify_room_excess_common_left.txt");
    const lines = textDownloads[0]!.content.trim().split("\n");
    expect(lines[0]).toBe(
      "# Közös többletfázis · bal · 4 pont (1, 2, 3, 4) · sáv 50–500 Hz · 6 ciklus · küszöb r ≥ 0,90/0,95, |τ| ≥ 0,2 ms, ≥ 1/3 okt. · egyenkénti kihagyás: az 1. és 2. pont nélkül nem áll meg"
    );
    expect(lines[1]!.split("\t")).toEqual([
      "# Hz",
      "Közös többlet-késleltetés (ms)",
      "Közös többletfázis (°)",
      "Szórás a pontok között (±) (°)",
      "Egyezés a pontok között",
      "Állapot",
      "Ok",
    ]);
    expect(lines.length).toBe(2 + res.freq.length);
    const at = (f: number) => lines.slice(2).map((l) => l.split("\t")).find((c) => Math.abs(Number(c[0]) - f) < 1)!;
    expect(at(150)[5]).toBe("Javítható");
    expect(at(95)[6]).toContain("völgy");
    expect(lines.join("\n")).not.toMatch(/hibás/i);
  });
});
