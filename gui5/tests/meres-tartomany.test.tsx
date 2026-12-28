/**
 * Állítható tartomány a mérési grafikonokon: a „Tartomány” ablak, az egérgörgő és az export ugyanazt az állapotot
 * használja; a hibás érték szöveges jelzést kap, és a grafikon nem változik. A valódi komponensek futnak.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { MeasurementResultMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const files: { name: string; content: string }[] = [];
vi.mock("@/dsp/presets", async (orig) => {
  const real = await orig<typeof import("@/dsp/presets")>();
  return { ...real, triggerTextDownload: (name: string, content: string) => files.push({ name, content }) };
});

import type { ChartSeries } from "@/components/chart/chartModel";
import { RANGE_STORAGE_KEY, readChartRanges, useChartPrefs } from "@/components/chart/chartPrefs";
import {
  axisLimits,
  checkRange,
  clipSeries,
  fitRanges,
  resolveChartView,
  withAxisRange,
  type ChartAxes,
} from "@/components/chart/chartRange";
import { ChartRangeButton } from "@/components/chart/ChartRangeButton";
import { MeasureChart } from "@/components/chart/MeasureChart";
import { useAppStore } from "@/store/appStore";
import { useToolsStore } from "@/store/toolsStore";
import { useMeasureStore } from "@/views/measure/measureStore";
import { ResultPage } from "@/views/measure/ResultPage";
import { translate } from "@/i18n";
import { click, loadI18nAndRo, q } from "./measureHarness";

const FREQS = [10, 20, 50, 100, 200, 500, 1000, 5000, 20000];
const SERIES: ChartSeries[] = [
  { id: "a", label: "1. pont", colorIndex: 0, kind: "measured", x: FREQS, y: [-41, -20, 3, 8, 2, 0, -1, -2, -12] },
];
const AXES: ChartAxes = { kind: "logFreq", domain: [20, 20000], yRange: [-30, 20], yUnit: "dB" };
const t = (k: string, v?: Record<string, string | number>) => translate("hu", k, v);

let host: HTMLDivElement;
let root: Root;
beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  localStorage.clear();
  files.length = 0;
  useChartPrefs.setState({ hidden: {}, table: {}, zoom: {} });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});
afterEach(() => {
  act(() => root.unmount());
  host.remove();
});

const chart = (over: Partial<Parameters<typeof MeasureChart>[0]> = {}) =>
  act(() =>
    root.render(
      <MeasureChart
        testId="c"
        label="Próba"
        xAxis={{ kind: "logFreq", title: "Frekvencia (Hz)", domain: [20, 20000] }}
        yAxis={{ title: "Szint (dB)", unit: "dB", range: [-30, 20], decimals: 1 }}
        series={SERIES}
        exportName="proba"
        wheelZoom="plain"
        {...over}
      />
    )
  );
const pair = (s: string | undefined) => s!.split(",").map(Number);
const xOf = (id = "c-wrap") => pair(q(id)!.dataset.xDomain);
const yOf = (id = "c-wrap") => pair(q(id)!.dataset.yRange);
const type = (id: string, value: string) =>
  act(() => {
    const el = q(id) as HTMLInputElement;
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value")!.set!.call(el, value);
    el.dispatchEvent(new Event("input", { bubbles: true }));
  });
const wheel = (id: string, deltaY: number) =>
  act(() => {
    q(id)!.dispatchEvent(new WheelEvent("wheel", { deltaY, clientX: 50.5, clientY: 10.5, bubbles: true, cancelable: true }));
  });
const open = async (id = "c") => {
  await act(async () => (q(`${id}-range`) as HTMLElement).click());
};
const value = (id: string) => (q(id) as HTMLInputElement).value;

describe("Tartomány: számítás", () => {
  it("az alapnál szélesebb tartomány is megmarad, és ezen belül lehet nagyítani", () => {
    const wide = withAxisRange(AXES, undefined, "x", [10, 200]);
    expect(resolveChartView(AXES, wide)).toMatchObject({ x: [10, 200], fullX: [10, 20000], xSet: true, ySet: false, zoomed: true });
    const both = withAxisRange(AXES, wide, "y", [-60, 40]);
    const v = resolveChartView(AXES, both);
    expect(v.x).toEqual([10, 200]);
    expect(v.y).toEqual([-60, 40]);
    // Visszaszűkítve az alapon belülre nem marad ott a kiszélesített teljes tartomány
    expect(resolveChartView(AXES, withAxisRange(AXES, both, "y", [-20, 10])).fullY).toEqual([-30, 20]);
    expect(resolveChartView(AXES, undefined)).toMatchObject({ x: [20, 20000], y: [-30, 20], zoomed: false });
  });

  it("időtengely: külön állítható, és rövidebb mérésnél a mérésre szorul", () => {
    const axes = { ...AXES, time: [0, 500] as [number, number] };
    const st = withAxisRange(axes, undefined, "t", [50, 400]);
    expect(resolveChartView(axes, st)).toMatchObject({ t: [50, 400], zoomed: true });
    expect(resolveChartView({ ...axes, time: [0, 300] }, st).t).toEqual([50, 300]);
    expect(checkRange(axes, "t", 0, 501)).toEqual({ field: "hi", code: "outside" });
  });

  it("hibák: nem szám, tartományon kívül, felcserélt és túl szűk", () => {
    expect(axisLimits(AXES, "x")).toEqual([10, 20000]);
    expect(checkRange(AXES, "x", 10, 200)).toBeNull();
    expect(checkRange(AXES, "x", NaN, 200)).toEqual({ field: "lo", code: "number" });
    expect(checkRange(AXES, "x", 5, 200)).toEqual({ field: "lo", code: "outside" });
    expect(checkRange(AXES, "x", 200, 200, "lo")).toEqual({ field: "lo", code: "order" });
    expect(checkRange(AXES, "x", 1000, 1001)).toEqual({ field: "hi", code: "narrow" });
    // Csak mély hangokra számolt grafikon: a határ a saját sávja; rögzített fázistengely: nem állítható
    expect(axisLimits({ ...AXES, domain: [20, 200] }, "x")).toEqual([20, 200]);
    expect(axisLimits({ ...AXES, yFixed: true }, "y")).toBeNull();
    expect(axisLimits({ ...AXES, yUnit: "s", yRange: [0, 1.2] }, "y")).toEqual([0, 12]);
    expect(axisLimits({ ...AXES, yUnit: "ms", yRange: [-1, 1] }, "y")).toEqual([-10, 10]);
  });

  it("igazítás a méréshez: a görbe szélessége, és 5 dB-re kerekített magassága", () => {
    expect(fitRanges(AXES, SERIES)).toEqual({ x: [10, 20000], y: [-45, 10] });
    expect(fitRanges(AXES, [])).toEqual({});
    expect(fitRanges({ ...AXES, yFixed: true }, SERIES)).toEqual({ x: [10, 20000] });
  });

  it("vágás: a sáv alakú görbe közepe is vele vágódik", () => {
    const [s] = clipSeries([{ ...SERIES[0]!, band: { center: FREQS } }], [50, 200]);
    expect(s).toMatchObject({ x: [50, 100, 200], y: [3, 8, 2], band: { center: [50, 100, 200] } });
  });

  it("a hibás tárolt bejegyzés kimarad", () => {
    localStorage.setItem(
      RANGE_STORAGE_KEY,
      JSON.stringify({ jo: { x: [10, 200], y: null, fullX: [10, 20000] }, rossz: { x: [200, 10] }, semmi: null })
    );
    expect(readChartRanges()).toEqual({ jo: { x: [10, 200], y: null, t: null, fullX: [10, 20000], keep: true } });
    localStorage.setItem(RANGE_STORAGE_KEY, "{");
    expect(readChartRanges()).toEqual({});
  });
});

describe("Tartomány: az ablak és a grafikon", () => {
  it("gyorsgomb, számmező, görgő és alaphelyzet ugyanazt a tartományt állítja", async () => {
    chart();
    await open();
    expect(value("c-range-x-lo")).toBe("20");
    expect(q("c-range-reset")!.getAttribute("aria-disabled")).toBe("true");
    click(q("c-range-bass"));
    expect(xOf()).toEqual([10, 200]);
    expect(value("c-range-x-lo")).toBe("10");
    expect(value("c-range-x-hi")).toBe("200");
    type("c-range-y-lo", "-50");
    expect(yOf()).toEqual([-50, 20]);
    // A görgős nagyítás a mezőkben is látszik
    wheel("c-wrap", -120);
    const [lo, hi] = xOf();
    expect(lo).toBeGreaterThan(10);
    expect(Number(value("c-range-x-lo"))).toBeCloseTo(lo!, 1);
    expect(Number(value("c-range-x-hi"))).toBeCloseTo(hi!, 1);
    expect(Number(value("c-range-y-lo"))).toBeCloseTo(yOf()[0]!, 1);
    click(q("c-range-full"));
    expect(xOf()).toEqual([20, 20000]);
    click(q("c-range-fit"));
    expect(xOf()).toEqual([10, 20000]);
    expect(yOf()).toEqual([-45, 10]);
    click(q("c-range-reset"));
    expect(xOf()).toEqual([20, 20000]);
    expect(yOf()).toEqual([-30, 20]);
    expect(useChartPrefs.getState().zoom).toEqual({});
  });

  it("hibás érték: a mező szöveggel jelez, a grafikon a régi tartományon marad", async () => {
    chart();
    await open();
    click(q("c-range-bass"));
    type("c-range-x-lo", "300");
    expect(q("c-range-x-error")!.textContent).toBe("A legkisebb értéknek a legnagyobb alatt kell lennie. A grafikon nem változott.");
    expect(q("c-range-x-lo")!.getAttribute("aria-invalid")).toBe("true");
    expect(q("c-range-x-hi")!.getAttribute("aria-invalid")).toBeNull();
    expect(xOf()).toEqual([10, 200]);
    type("c-range-x-lo", "3");
    expect(q("c-range-x-error")!.textContent).toContain("10 és 20");
    type("c-range-x-lo", "");
    expect(q("c-range-x-error")!.textContent).toContain("Adj meg egy számot.");
    expect(xOf()).toEqual([10, 200]);
    // A javított érték azonnal érvényes, a hiba eltűnik
    type("c-range-x-lo", "30");
    expect(q("c-range-x-error")!.textContent).toBe("");
    expect(xOf()).toEqual([30, 200]);
  });

  it("a táblázat és a szövegexport is a beállított tartományt adja, és a fájl kiírja", async () => {
    chart();
    click(q("c-export"));
    expect(files[0]!.content.trim().split("\n")).toHaveLength(1 + FREQS.length);
    // A puszta görgős nagyításból nem vész el adat (J3)
    wheel("c-wrap", -120);
    click(q("c-export"));
    expect(files.pop()!.content.trim().split("\n")).toHaveLength(1 + FREQS.length);
    await open();
    click(q("c-range-bass"));
    click(q("c-export"));
    const lines = files[1]!.content.trim().split("\n");
    expect(lines[0]).toBe("# Tartomány: 10,0 Hz – 200 Hz");
    expect(lines.slice(2).map((l) => Number(l.split("\t")[0]))).toEqual([10, 20, 50, 100, 200]);
    click(q("c-table-toggle"));
    expect(q("c-table")!.querySelectorAll("tbody tr")).toHaveLength(5);
  });

  it("az ablakban beállított tartomány a tárban marad, a puszta görgetés nem kerül oda", async () => {
    chart();
    wheel("c-wrap", -120);
    expect(localStorage.getItem(RANGE_STORAGE_KEY)).toBeNull();
    await open();
    click(q("c-range-bass"));
    expect(readChartRanges().c!.x).toEqual([10, 200]);
    click(q("c-range-reset"));
    expect(readChartRanges()).toEqual({});
  });

  it("időtengelyes grafikonon nincs Mély és Teljes gomb; a rögzített fázistengely nem állítható", async () => {
    chart({
      xAxis: { kind: "linTime", title: "Idő (ms)" },
      series: [{ id: "t", label: "ETC", colorIndex: 0, kind: "measured", x: [0, 100, 200], y: [0, -20, -40], wrap: true }],
    });
    await open();
    expect(q("c-range-bass")).toBeNull();
    expect(q("c-range-y")).toBeNull();
    type("c-range-x-hi", "120");
    expect(xOf()).toEqual([0, 120]);
  });

  it("saját rajzolójú grafikon (spektrogram, vízesés): az összetevő önállóan, időtengellyel is használható", async () => {
    act(() =>
      root.render(<ChartRangeButton chartId="s" axes={{ ...AXES, time: [0, 500] }} xTitle="Frekvencia (Hz)" yTitle="Szint (dB)" t={t} />)
    );
    await open("s");
    expect(q("s-range-fit")).toBeNull();
    type("s-range-t-hi", "300");
    expect(useChartPrefs.getState().zoom.s).toMatchObject({ t: [0, 300], keep: true });
  });

  it("Eredmény oldal: a két grafikon egy tartományt használ, a gomb és a görgő is mindkettőt állítja", async () => {
    const f = [20, 40, 80, 160, 1000, 20000];
    act(() =>
      useToolsStore.getState().loadSavedMeasurement({
        type: "measurement_result",
        channel: "left",
        snr_db: 40,
        peak_db: -10,
        point_count: 1,
        points: [{ id: 1, snr_db: 40, peak_db: -10, has_ir: true }],
        freqs: f,
        measured_dbs: f.map((_, i) => i),
        target_dbs: f.map(() => 0),
        bands: [],
      } as unknown as MeasurementResultMessage)
    );
    act(() => useMeasureStore.setState({ page: "result" }));
    act(() => root.render(<ResultPage t={t} wheelZoom="plain" />));
    await open("res");
    click(q("res-range-bass"));
    for (const id of ["res-before-canvas-wrap", "res-after-canvas-wrap"]) expect(xOf(id)).toEqual([10, 200]);
    wheel("res-after-canvas-wrap", -120);
    expect(xOf("res-before-canvas-wrap")).toEqual(xOf("res-after-canvas-wrap"));
    expect(yOf("res-before-canvas-wrap")).toEqual(yOf("res-after-canvas-wrap"));
    expect(xOf("res-before-canvas-wrap")[0]).toBeGreaterThan(10);
    click(q("res-range-bass"));
    click(q("btn-res-export"));
    const rows = files[0]!.content.trim().split("\n");
    expect(rows[0]).toContain("Tartomány: 10,0 Hz – 200 Hz");
    expect(rows).toHaveLength(2 + 4);
  });
});
