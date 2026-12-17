/**
 * F2: a közös mérési grafikon (`MeasureChart` + `ChartLegend`) és az átköltöztetett rajzolók.
 * A valódi komponenseket rendereli: kurzorérték a jelmagyarázatban, billentyűs és egeres kurzor, a görbe
 * elrejtése (és hogy nézetváltás után is rejtve marad), táblázat, állapotok a grafikon helyén. A fázispanel a
 * valódi motor `analysis_result` fixture-jeivel fut (`tests/fixtures/room-analysis`, lásd room-phase-r3a.test.tsx).
 *
 * A jsdom nem rajzol vászonra és nem méretez: a `getContext` egy mindent elnyelő 2D-környezetet ad, a
 * `getBoundingClientRect` 600 × 200 px-et. Így a grafikon a valódi rajzolási és leképezési útján fut.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisMinExcessResult, AnalysisPhaseResult, ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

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
const textDownloads: { name: string; content: string }[] = [];
vi.mock("@/dsp/presets", async (orig) => {
  const real = await orig<typeof import("@/dsp/presets")>();
  return { ...real, triggerTextDownload: (name: string, content: string) => textDownloads.push({ name, content }) };
});

import { MeasureChart } from "@/components/chart/MeasureChart";
import { useChartPrefs } from "@/components/chart/chartPrefs";
import {
  buildExportText,
  formatFreq,
  formatValue,
  stepCursor,
  valueAt,
  type ChartSeries,
} from "@/components/chart/chartModel";
import { RoomCurveCanvas } from "@/components/dialogs/RoomCurveCanvas";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { SERIES_CAP, SERIES_DASH, SERIES_WIDTH } from "@/theme/chartSeries";
import { renderMeasure, resetMeasure } from "./measureHarness";

const FIX = path.resolve(__dirname, "fixtures/room-analysis");
const fx = <T,>(name: string): T => JSON.parse(fs.readFileSync(path.join(FIX, name), "utf8")) as T;
const PHASE = fx<AnalysisPhaseResult>("phase_left.json");
const MIN = fx<AnalysisMinExcessResult>("min_phase_left.json");
const POINT = PHASE.point_id;

const W = 600;
const H = 200;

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
  // mindent elnyelő 2D-környezet (a jsdom nem rajzol)
  const ctx = new Proxy({} as Record<string | symbol, unknown>, {
    get: (target, prop) => (prop in target ? target[prop] : () => ({ width: 0 })),
    set: (target, prop, value) => {
      target[prop] = value;
      return true;
    },
  });
  HTMLCanvasElement.prototype.getContext = (() => ctx) as unknown as HTMLCanvasElement["getContext"];
  Element.prototype.getBoundingClientRect = () =>
    ({ left: 0, top: 0, right: W, bottom: H, width: W, height: H, x: 0, y: 0, toJSON: () => ({}) }) as DOMRect;
});

/** 10 Hz – 20 kHz, 1/48 oktávonként; y = 6 dB × log2(f / 1 kHz): 1 kHz-en 0, 2 kHz-en +6 dB. */
const GRID: number[] = [];
for (let f = 10; f <= 20000 * 1.0001; f *= Math.pow(2, 1 / 48)) GRID.push(f);
GRID.push(1000);
GRID.sort((a, b) => a - b);
const slope = (k: number): ChartSeries => ({
  id: `s${k}`,
  label: `#${k + 1} · bal · Mért`,
  colorIndex: k,
  kind: k === 0 ? "measured" : "minimum",
  x: GRID,
  y: GRID.map((f) => (k + 1) * 6 * Math.log2(f / 1000)),
});

beforeEach(() => {
  sent.length = 0;
  textDownloads.length = 0;
  useChartPrefs.setState({ hidden: {}, table: {} });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
});

describe("F2: kurzorérték és formázás (chartModel)", () => {
  it("log-frekvenciás interpoláció, burkolt fázisnál nincs átlagolás a ±180°-os ugráson át", () => {
    const s = slope(0);
    expect(valueAt(s, 1000, "logFreq")).toBeCloseTo(0, 9);
    expect(valueAt(s, 2000, "logFreq")).toBeCloseTo(6, 6);
    expect(valueAt(s, 5, "logFreq")).toBeNull();
    const wrap: ChartSeries = { ...s, x: [100, 200], y: [170, -170], wrap: true };
    expect(valueAt(wrap, 120, "logFreq")).toBe(170);
    expect(valueAt(wrap, 190, "logFreq")).toBe(-170);
    const gap: ChartSeries = { ...s, x: [100, 200, 400], y: [1, null, 3] };
    expect(valueAt(gap, 150, "logFreq")).toBe(1);
  });

  it("billentyűlépés: 1/48 oktáv, Shift 1/3 oktáv, a tartomány szélén megáll", () => {
    expect(stepCursor(1000, 1, false, "logFreq", [20, 20000])).toBeCloseTo(1000 * Math.pow(2, 1 / 48), 6);
    expect(stepCursor(1000, -1, true, "logFreq", [20, 20000])).toBeCloseTo(1000 / Math.pow(2, 1 / 3), 6);
    expect(stepCursor(19900, 1, true, "logFreq", [20, 20000])).toBe(20000);
  });

  it("magyar és angol szám: „1,00 kHz”, „−25,7°”, „+6,0 dB”", () => {
    expect(formatFreq(1000, "hu")).toBe("1,00 kHz");
    expect(formatFreq(105, "hu")).toBe("105 Hz");
    expect(formatFreq(12500, "en")).toBe("12.5 kHz");
    expect(formatValue(-25.71, { unit: "°", decimals: 1, signed: true }, "hu")).toBe("−25,7°");
    expect(formatValue(6, { unit: "dB", decimals: 1, signed: true }, "hu")).toBe("+6,0 dB");
  });

  it("az export a látható görbéket írja, géppel olvasható oszlopokkal", () => {
    const txt = buildExportText([slope(0), slope(1)], "logFreq", "Frekvencia (Hz)", "Szint (dB)").split("\n");
    expect(txt[0]).toBe("# Frekvencia (Hz)\t#1 · bal · Mért – Szint (dB)\t#2 · bal · Mért – Szint (dB)");
    const row1k = txt.find((l) => l.startsWith("1000.00\t"))!;
    expect(row1k.split("\t").map(Number)).toEqual([1000, 0, 0]);
  });

  it("a nem folytonos vonal legalább 2 px vastag, a pontozott kerek végű (sötét témán is látható)", () => {
    for (const k of Object.keys(SERIES_DASH) as (keyof typeof SERIES_DASH)[]) {
      expect(SERIES_WIDTH[k]).toBeGreaterThanOrEqual(2);
      if (SERIES_DASH[k].includes(0)) expect(SERIES_CAP[k]).toBe("round");
    }
  });
});

describe("F2: MeasureChart és ChartLegend (valódi komponens)", () => {
  let container: HTMLDivElement;
  let root: Root;
  beforeEach(() => {
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
  });
  afterEach(() => {
    act(() => root.unmount());
    container.remove();
  });
  const q = (id: string) => container.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
  const text = (id: string) => q(id)?.textContent ?? null;
  const render = (series: ChartSeries[], extra: Partial<Parameters<typeof MeasureChart>[0]> = {}) =>
    act(() =>
      root.render(
        <MeasureChart
          testId="tc"
          label="Próba"
          xAxis={{ kind: "logFreq", title: "Frekvencia (Hz)", domain: [20, 20000] }}
          yAxis={{ title: "Szint (dB)", unit: "dB", range: [-24, 24], decimals: 1, signed: true }}
          series={series}
          exportName="proba"
          {...extra}
        />
      )
    );
  const key = (k: string, shift = false) =>
    act(() => {
      q("tc-wrap")!.dispatchEvent(new KeyboardEvent("keydown", { key: k, shiftKey: shift, bubbles: true }));
    });
  /** Egér a vásznon: a leképezés ugyanaz, mint a rajzolóé (bal margó 50 px, jobb 12 px). */
  const pxOf = (f: number) => 50 + ((Math.log10(f) - Math.log10(20)) / (Math.log10(20000) - Math.log10(20))) * (W - 62);
  const mouse = (type: string, f: number) =>
    act(() => {
      const ev = new MouseEvent(type, { clientX: pxOf(f), clientY: 50, bubbles: true });
      Object.defineProperty(ev, "pointerType", { value: "mouse" });
      q("tc-wrap")!.dispatchEvent(ev);
    });

  it("a kurzor 1 kHz-en indul; a jelmagyarázat minden görbénél egységgel írja az értéket", () => {
    render([slope(0), slope(1)]);
    expect(q("tc")).not.toBeNull();
    expect(q("tc-wrap")?.getAttribute("tabindex")).toBe("0");
    expect(text("tc-cursor-x")).toBe("Kurzor 1,00 kHz · H5 (+21 cent)");
    expect(text("tc-value-s0")).toBe("0,0 dB");
    expect(text("tc-value-s1")).toBe("0,0 dB");
    expect(q("tc-toggle-s0")).not.toBeNull();
  });

  it("billentyű: → 1/48 oktáv, Shift+→ 1/3 oktáv, Home; az értékek frissülnek", () => {
    render([slope(0), slope(1)]);
    key("ArrowRight");
    expect(Number(q("tc-wrap")!.dataset.cursor)).toBeCloseTo(1000 * Math.pow(2, 1 / 48), 6);
    // 1/48 oktáv × 6 dB/oktáv = 0,125 dB
    expect(text("tc-value-s0")).toBe("+0,1 dB");
    key("ArrowRight", true);
    expect(Number(q("tc-wrap")!.dataset.cursor)).toBeCloseTo(1000 * Math.pow(2, 1 / 48 + 1 / 3), 6);
    expect(text("tc-value-s1")).toBe("+4,3 dB"); // 2 × 6 × (1/48 + 1/3) = 4,25
    expect(q("tc-wrap")!.dataset.locked).toBe("true");
    key("Home");
    expect(text("tc-cursor-x")).toBe("Kurzor 20,0 Hz · D♯0 (+49 cent)");
    key("Escape");
    expect(q("tc-wrap")!.dataset.locked).toBe("false");
  });

  it("egér: követ, kattintásra rögzül, rögzítve nem mozdul", () => {
    render([slope(0)]);
    mouse("pointermove", 2000);
    expect(text("tc-cursor-x")).toBe("Kurzor 2,00 kHz · H6 (+21 cent)");
    expect(text("tc-value-s0")).toBe("+6,0 dB");
    mouse("click", 2000);
    expect(q("tc-wrap")!.dataset.locked).toBe("true");
    mouse("pointermove", 500);
    expect(text("tc-cursor-x")).toBe("Kurzor 2,00 kHz · H6 (+21 cent)");
    mouse("click", 500);
    expect(q("tc-wrap")!.dataset.locked).toBe("false");
    expect(text("tc-value-s0")).toBe("−6,0 dB");
  });

  it("a jelölőnégyzet elrejti a görbét, és újracsatolás (nézetváltás) után is rejtve marad", () => {
    render([slope(0), slope(1)]);
    act(() => q("tc-toggle-s1")!.click());
    expect((q("tc-toggle-s1") as HTMLInputElement).checked).toBe(false);
    expect(text("tc-value-s1")).toBe("(rejtve)");
    expect(text("tc-value-s0")).toBe("0,0 dB");
    act(() => root.render(<div />));
    render([slope(0), slope(1)]);
    expect((q("tc-toggle-s1") as HTMLInputElement).checked).toBe(false);
    // a táblázat és az export csak a látható görbét adja
    act(() => q("tc-table-toggle")!.click());
    const table = q("tc-table")!;
    expect(table.querySelectorAll("thead th").length).toBe(2);
    expect(q("tc")).toBeNull(); // a vászon helyén a táblázat
    act(() => q("tc-export")!.click());
    expect(textDownloads[0]!.name).toBe("proba.txt");
    expect(textDownloads[0]!.content.split("\n")[0]!.split("\t")).toHaveLength(2);
  });

  it("a táblázat a saját keretében görget: a keretén csak `overflow-auto` van, a grafikon és az állapotdoboz vág (2026-12-17, H3)", () => {
    // A jsdom nem számol kaszkádot; a hiba az volt, hogy a táblázat keretén az `overflow-hidden` és az
    // `overflow-auto` együtt szerepelt, és a CSS-sorrend miatt a `hidden` nyert (élőben a scrollTop 0 maradt).
    render([slope(0)]);
    expect(q("tc-wrap")!.classList.contains("overflow-hidden")).toBe(true);
    act(() => q("tc-table-toggle")!.click());
    expect(q("tc-table")).not.toBeNull();
    const wrap = q("tc-wrap")!;
    expect(wrap.classList.contains("overflow-auto")).toBe(true);
    expect(wrap.classList.contains("overflow-hidden")).toBe(false);
    render([]);
    expect(q("tc-state")).not.toBeNull();
    expect(q("tc-wrap")!.classList.contains("overflow-hidden")).toBe(true);
  });

  it("egyetlen görbe: egy sor, jelölőnégyzet nélkül", () => {
    render([slope(0)]);
    expect(q("tc-legend-s0")).not.toBeNull();
    expect(q("tc-toggle-s0")).toBeNull();
  });

  it("állapotok a grafikon helyén: töltés az előző eredmény fölött, hiba „Újra” gombbal", () => {
    render([slope(0)], { state: { kind: "loading" } });
    expect(q("tc")).not.toBeNull();
    expect(q("tc-state")?.dataset.state).toBe("loading");
    expect(text("tc-state")).toContain("Számolás");
    const retry = vi.fn();
    render([], { state: { kind: "error", text: "Hiba szövege", onRetry: retry, testId: "tc-err" } });
    expect(q("tc")).toBeNull();
    expect(text("tc-err")).toContain("Hiba szövege");
    expect(q("tc-err")?.getAttribute("role")).toBe("alert");
    act(() => q("tc-retry")!.click());
    expect(retry).toHaveBeenCalledTimes(1);
    expect(q("tc-legend")).toBeNull();
  });
});

describe("F2 (F3): a rajzolók a Mérés nézetben", () => {
  let container: HTMLDivElement;
  let root: Root;
  beforeEach(() => {
    container = document.createElement("div");
    document.body.appendChild(container);
    root = createRoot(container);
    useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
    useDspStore.setState({ caps: ["library", "room_analysis", "room_phase"] });
    useToolsStore.setState((prev) => ({
      room: {
        ...prev.room,
        channel: "left",
        result: { channel: "left", point_count: 1 } as never,
        pointCount: 1,
        points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: true }],
        analysis: {},
      },
    }));
    resetMeasure("phase");
  });
  afterEach(() => {
    act(() => root.unmount());
    container.remove();
  });
  const q = (id: string) => container.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
  const click = (id: string) => act(() => q(id)!.dispatchEvent(new MouseEvent("click", { bubbles: true })));
  type Req = Extract<ClientMessage, { type: "analysis_request" }>;
  const reqs = () => sent.filter((m): m is Req => m.type === "analysis_request");
  const deliverLast = () =>
    act(() => {
      const r = reqs().at(-1)!;
      useToolsStore.getState().ingestServerMessage({ ...(r.kind === "phase" ? PHASE : MIN), req: r.req } as never);
    });

  it("Fázis: „Számolás…” a helyén, jelmagyarázat a motor értékeivel, a rejtés nézetváltás után is megmarad", () => {
    const before = reqs().length;
    renderMeasure(root);
    expect(q("room-phase-canvas-state")?.dataset.state).toBe("loading");
    deliverLast();
    deliverLast();
    expect(reqs().slice(before).map((r) => r.kind)).toEqual(["phase", "min_phase"]);
    expect(q("room-phase-canvas")).not.toBeNull();
    // a kurzor 1 kHz-en: a mért görbe értéke a fixture-ből, burkolt fázis, fok egységgel
    const i1k = PHASE.f.findIndex((f) => f >= 1000);
    const expected = PHASE.ph[i1k];
    expect(q("room-phase-canvas-cursor-x")?.textContent).toBe("Kurzor 1,00 kHz · H5 (+21 cent)");
    const id = `p${POINT}-measured`;
    const v = q(`room-phase-canvas-value-${id}`)!.textContent!;
    expect(v).toMatch(/°$/);
    expect(Math.abs(Number(v.replace("−", "-").replace(",", ".").replace("°", "")) - (expected as number))).toBeLessThan(
      Math.abs((PHASE.ph[i1k] as number) - (PHASE.ph[i1k - 1] as number)) + 0.06
    );
    expect(q(`room-phase-canvas-legend-${id}`)?.textContent).toContain("1. pont · Mért");
    expect(q(`room-phase-canvas-legend-p${POINT}-min`)?.textContent).toContain("Minimálfázis");

    act(() => q(`room-phase-canvas-toggle-p${POINT}-min`)!.click());
    expect(q(`room-phase-canvas-value-p${POINT}-min`)?.textContent).toBe("(rejtve)");
    click("meas-group-time");
    expect(q("room-phase-canvas")).toBeNull();
    click("meas-group-freq");
    // a csoport a legutóbbi nézetére tér vissza
    expect(q("meas-view-phase")?.getAttribute("aria-pressed")).toBe("true");
    expect((q(`room-phase-canvas-toggle-p${POINT}-min`) as HTMLInputElement).checked).toBe(false);
    // tengelycím a vásznon belül: a vászon fölötti egységsor megszűnt
    expect(container.textContent).not.toContain("Fázis (fok)");
  });

  it("hiba a grafikon helyén: a szöveg és az „Újra” gomb, ami újra kér", () => {
    renderMeasure(root);
    act(() => {
      const r = reqs().at(-1)!;
      useToolsStore.getState().ingestServerMessage({
        type: "measurement_error",
        step_id: `analysis_${r.kind}`,
        error: "BUSY",
        point_id: POINT,
        channel: "left",
        kind: r.kind,
        req: r.req,
        message: "",
      } as never);
    });
    // a második görbe kérése a hiba után megy ki (egyszerre egy); arra is hiba jön
    act(() => {
      const r = reqs().at(-1)!;
      useToolsStore.getState().ingestServerMessage({
        type: "measurement_error",
        step_id: `analysis_${r.kind}`,
        error: "BUSY",
        point_id: POINT,
        channel: "left",
        kind: r.kind,
        req: r.req,
        message: "",
      } as never);
    });
    expect(q("room-an-error")?.textContent).toContain("elemzési sora tele van");
    expect(q("room-phase-canvas-state")?.dataset.state).toBe("error");
    const n = reqs().length;
    click("room-phase-canvas-retry");
    // az „Újra” a hibásakat sorban kéri újra: az első azonnal megy
    expect(reqs().length).toBe(n + 1);
  });

  it("szobakorrekció görbéje: témaszín, vonalminta és név a jelmagyarázatban; beégetett szín nincs", () => {
    const freqs = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];
    const result = {
      type: "measurement_result",
      channel: "left",
      freqs,
      measured_dbs: freqs.map((_, i) => i - 5),
      target_dbs: freqs.map(() => 0),
      bands: [],
    } as unknown as MeasurementResultMessage;
    act(() => root.render(<RoomCurveCanvas result={result} eqMode="mono" as never />));
    expect(q("room-curve-canvas")).not.toBeNull();
    expect(q("room-curve-canvas-legend-measured")?.textContent).toContain("Eredeti (mért) válasz");
    expect(q("room-curve-canvas-legend-measured")?.textContent).not.toContain("●");
    expect(q("room-curve-canvas-value-measured")?.textContent).toBe("0,0 dB"); // 1 kHz: index 5 → 0 dB
    expect(q("room-curve-canvas-legend-target")?.querySelector("svg")?.dataset.kind).toBe("target");
    const stroke = q("room-curve-canvas-legend-measured")!.querySelector("line")!.getAttribute("stroke");
    expect(stroke).toBe("var(--series-1)");

    // R20 / 7.1.5: a grafikonforrásokban és a Mérés nézetben nincs beégetett hex-szín
    const measureDir = path.resolve(process.cwd(), "src/views/measure");
    for (const f of [
      "src/components/chart/MeasureChart.tsx",
      "src/components/chart/ChartLegend.tsx",
      "src/components/chart/chartModel.ts",
      "src/components/dialogs/RoomCurveCanvas.tsx",
      "src/components/dialogs/RoomAnalysisPlots.tsx",
      "src/components/dialogs/RoomCorrectionDialog.tsx",
      ...fs.readdirSync(measureDir).map((n) => `src/views/measure/${n}`),
    ]) {
      const src = fs.readFileSync(path.resolve(process.cwd(), f), "utf8");
      expect(src.match(/#[0-9a-fA-F]{3,8}\b/g), f).toBeNull();
    }
  });
});
