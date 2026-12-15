/**
 * V3 3b-2 – Eszközök › Összevetés oldal (J5) tesztek.
 * A valódi komponenseket (`CompareView`, `CompareStage`, `CompareInspector`, `EqTargetPopover`),
 * a `compareStore`-t és a `compareMath` függvényeket hívja; a `fetch`-et és a WS-küldést megfigyeli.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act, type ReactNode } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { interpolateLogF, makeLogGrid, smoothVariableOctave } from "@/dsp/headphoneTarget";
import { measurementCacheKey, writeCachedCurve } from "@/dsp/hpCurveCache";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import {
  HP_COMPARE_SERIES_KINDS,
  HP_SERIES_DASH,
  SERIES_DASH,
} from "@/theme/chartSeries";
import { buildToolsViewSlots } from "@/views/ToolsView";
import {
  collectUniqueTargetBands,
  computeHeadphoneSeries,
} from "@/views/tools/compare/compareMath";
import {
  COMPARE_STORAGE_KEY,
  defaultSeriesVisibility,
  useCompareStore,
} from "@/views/tools/compare/compareStore";
import { EqTargetPopover } from "@/views/sound/EqTargetPopover";
import * as wsSession from "@/ws/session";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

let container: HTMLDivElement | null = null;
let root: Root | null = null;
let sendSpy: ReturnType<typeof vi.spyOn>;

function renderNode(node: ReactNode): void {
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  act(() => {
    root!.render(node);
  });
}

function unmountNode(): void {
  if (root) {
    act(() => {
      root!.unmount();
    });
  }
  container?.remove();
  container = null;
  root = null;
  document.body.innerHTML = "";
}

function byTestId<T extends HTMLElement = HTMLElement>(id: string): T {
  const el = document.querySelector<T>(`[data-testid="${id}"]`);
  if (!el) throw new Error(`Hiányzó elem: data-testid="${id}"`);
  return el;
}

function queryTestId<T extends HTMLElement = HTMLElement>(id: string): T | null {
  return document.querySelector<T>(`[data-testid="${id}"]`);
}

function clickEl(el: HTMLElement): void {
  act(() => {
    el.click();
  });
}

function setControlValue(el: HTMLSelectElement | HTMLInputElement, value: string): void {
  const proto = el instanceof HTMLSelectElement ? HTMLSelectElement.prototype : HTMLInputElement.prototype;
  const setter = Object.getOwnPropertyDescriptor(proto, "value")!.set!;
  act(() => {
    setter.call(el, value);
    el.dispatchEvent(new Event(el instanceof HTMLSelectElement ? "change" : "input", { bubbles: true }));
    el.dispatchEvent(new Event("change", { bubbles: true }));
  });
}

function makeCsvFromCurve(freq: number[], db: number[]): string {
  return ["frequency,raw", ...freq.map((f, i) => `${f.toFixed(2)},${db[i]!.toFixed(3)}`)].join("\n");
}

const TEST_GRID = makeLogGrid(20, 20000, 12);
const CURVE_A = {
  freq: TEST_GRID,
  db: TEST_GRID.map((f) => 82 + 4 * Math.sin(Math.log2(f / 200)) + (f > 4000 && f < 6000 ? 6 : 0)),
};
const CURVE_B = {
  freq: TEST_GRID,
  db: TEST_GRID.map((f) => 78 + 3 * Math.cos(Math.log2(f / 500))),
};

const SAMPLE_INDEX = [
  { name: "Alpha Model 1", path: "oratory1990/over-ear/Alpha Model 1", source: "oratory1990" },
  { name: "Beta Model 2", path: "oratory1990/in-ear/Beta Model 2", source: "oratory1990" },
  { name: "Gamma Model 3", path: "oratory1990/over-ear/Gamma Model 3", source: "oratory1990" },
  { name: "Delta Model 4", path: "oratory1990/over-ear/Delta Model 4", source: "oratory1990" },
];

beforeAll(() => {
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  (window as unknown as { AQ_I18N: unknown }).AQ_I18N = sandbox.window.AQ_I18N;
});

beforeEach(() => {
  localStorage.clear();
  window.AUTOEQ_GLOBAL_INDEX = [...SAMPLE_INDEX];
  useAppStore.setState({ connectionPhase: "connected", lang: "hu", activeView: "tools", toolsPage: "compare", sampleRate: 48000 });
  useDspStore.setState({ bands: [{ type: 1, mode: 0, slope: 0, freq: 1000, gain: 2, q: 1, width: 4 }] });
  useTargetLibrary.setState({ loaded: true, items: [], unreadable: [], readOnly: false, problem: null, chars: 0 });
  useTargetOverlayStore.getState().resetForTests();
  useCompareStore.getState().resetForTests();
  sendSpy = vi.spyOn(wsSession, "sendEngineMessage").mockImplementation(() => true);
});

afterEach(() => {
  unmountNode();
  sendSpy.mockRestore();
  vi.restoreAllMocks();
});

describe("3b-2: chartSeries, compareMath és szigorú szabályok", () => {
  it("az öt hp-* fajta öt különböző mintát kap, a régi SERIES_DASH kulcsok változatlanok", () => {
    expect(SERIES_DASH.measured).toEqual([]);
    expect(SERIES_DASH.minimum).toEqual([8, 4]);
    expect(SERIES_DASH.excess).toEqual([0, 6]);
    expect(SERIES_DASH.target).toEqual([10, 5, 0, 5]);
    expect(SERIES_DASH.corrected).toEqual([0, 4]);
    expect(SERIES_DASH.error).toEqual([14, 4, 3, 4]);

    const patterns = HP_COMPARE_SERIES_KINDS.map((k) => HP_SERIES_DASH[k].join(","));
    expect(new Set(patterns).size).toBe(5);
  });

  it("normalizálás 500 Hz-en / 1 kHz-en 0 dB-t ad; simítás csak nyers/kiegyenlített/hiba görbére hat; hiba = nyers − cél", () => {
    const s1k = computeHeadphoneSeries({
      id: "a",
      colorIndex: 0,
      rawCurve: CURVE_A,
      targetId: "builtin:hp_neutral",
      targetKindFallback: "headphone",
      eqBands: [{ type: 1, mode: 0, slope: 0, freq: 1000, gain: 3, q: 1, width: 4 }],
      norm: "1k",
      smoothing: false,
      tolerance: "normal",
      sampleRate: 48000,
      libraryItems: [],
      remoteTargets: {},
    });
    expect(interpolateLogF({ freq: s1k.freq, db: s1k.rawDb }, [1000])[0]).toBeCloseTo(0, 5);
    expect(interpolateLogF({ freq: s1k.freq, db: s1k.targetDb! }, [1000])[0]).toBeCloseTo(0, 5);
    // Hiba = nyers − cél a normalizálás után
    for (let i = 0; i < s1k.freq.length; i += 10) {
      expect(s1k.errorDb![i]).toBeCloseTo(s1k.rawDb[i]! - s1k.targetDb![i]!, 6);
    }

    const s500 = computeHeadphoneSeries({
      id: "a",
      colorIndex: 0,
      rawCurve: CURVE_A,
      targetId: "builtin:hp_neutral",
      targetKindFallback: "headphone",
      eqBands: [{ type: 1, mode: 0, slope: 0, freq: 1000, gain: 3, q: 1, width: 4 }],
      norm: "500",
      smoothing: false,
      tolerance: "normal",
      sampleRate: 48000,
      libraryItems: [],
      remoteTargets: {},
    });
    expect(interpolateLogF({ freq: s500.freq, db: s500.rawDb }, [500])[0]).toBeCloseTo(0, 5);

    // Simítás BE: a nyers megegyezik a smoothVariableOctave kimenetével, a cél és az EQ változatlan marad
    const sSmooth = computeHeadphoneSeries({
      id: "a",
      colorIndex: 0,
      rawCurve: CURVE_A,
      targetId: "builtin:hp_neutral",
      targetKindFallback: "headphone",
      eqBands: [{ type: 1, mode: 0, slope: 0, freq: 1000, gain: 3, q: 1, width: 4 }],
      norm: "1k",
      smoothing: true,
      tolerance: "normal",
      sampleRate: 48000,
      libraryItems: [],
      remoteTargets: {},
    });
    const expectedSmooth = smoothVariableOctave(sSmooth.freq, interpolateLogF(CURVE_A, sSmooth.freq));
    const at1k = interpolateLogF({ freq: sSmooth.freq, db: expectedSmooth }, [1000])[0]!;
    expect(sSmooth.rawDb[40]).toBeCloseTo(expectedSmooth[40]! - at1k, 5);
    expect(sSmooth.targetDb).toEqual(s1k.targetDb);
    expect(sSmooth.eqDb).toEqual(s1k.eqDb);
    // Hiba a simított nyersből számolódik
    expect(sSmooth.errorDb![40]).toBeCloseTo(sSmooth.rawDb[40]! - sSmooth.targetDb![40]!, 6);

    // Két fejhallgató közös célja egyetlen célsávot ad
    const sB = computeHeadphoneSeries({
      id: "b",
      colorIndex: 1,
      rawCurve: CURVE_B,
      targetId: "builtin:hp_neutral",
      targetKindFallback: "headphone",
      eqBands: null,
      norm: "1k",
      smoothing: false,
      tolerance: "normal",
      sampleRate: 48000,
      libraryItems: [],
      remoteTargets: {},
    });
    expect(sB.eqDb).toBeNull();
    expect(sB.equalizedDb).toBeNull();
    expect(collectUniqueTargetBands([s1k, sB])).toHaveLength(1);
  });
});

describe("3b-2: Összevetés oldal (J5) felületi viselkedés", () => {
  it("oldalnyitásra nincs fetch; kattintásra tölt le; előnézet csak gyorsítótárban lévő mérésnél van; max 3 fejhallgató", async () => {
    // Csak a 2. modell (Beta Model 2) van előre gyorsítótárban -> pontosan 1 sparkline jelenhet meg
    writeCachedCurve(measurementCacheKey(SAMPLE_INDEX[1]!), CURVE_B);

    const fetchMock = vi.spyOn(globalThis, "fetch").mockImplementation(async () => {
      return new Response(makeCsvFromCurve(CURVE_A.freq, CURVE_A.db), { status: 200 });
    });

    const slots = buildToolsViewSlots("compare");
    renderNode(
      <>
        {slots.toolbar}
        {slots.stage}
        {slots.inspector}
      </>
    );

    // Oldalnyitásra egyetlen hálózati kérés sem indulhat
    expect(fetchMock).not.toHaveBeenCalled();
    expect(sendSpy).not.toHaveBeenCalled();

    // Sparkline csak a gyorsítótárban lévő 1 modellnél jelenik meg
    expect(document.querySelectorAll('[data-testid="hpc-cached-sparkline"]')).toHaveLength(1);

    // Kattintás az 1. modellre -> letöltés indul (fetch == 1)
    const modelBtns = Array.from(document.querySelectorAll<HTMLButtonElement>('[data-testid="btn-hpc-add-model"]'));
    await act(async () => {
      modelBtns[0]!.click();
    });
    expect(fetchMock).toHaveBeenCalledTimes(1);

    // Kattintás a 2. (gyorsítótárazott) és 3. modellre -> 3 fejhallgató
    await act(async () => {
      modelBtns[1]!.click();
    });
    expect(fetchMock).toHaveBeenCalledTimes(1); // gyorsítótárból jött!

    await act(async () => {
      modelBtns[2]!.click();
    });
    expect(fetchMock).toHaveBeenCalledTimes(2);
    expect(useCompareStore.getState().items).toHaveLength(3);

    // 4. fejhallgató nem adható hozzá
    const added4th = await useCompareStore.getState().addAutoEqHeadphone(SAMPLE_INDEX[3]!);
    expect(added4th).toBe(false);
    expect(useCompareStore.getState().items).toHaveLength(3);
    expect(sendSpy).not.toHaveBeenCalled();
  });

  it("jelmagyarázat, forrás, javítás nélküli sorok hiánya, hiba alapból KI, simítás felirata, sávcímke-csík és tengelyfelirat", () => {
    useCompareStore.setState({
      items: [
        {
          id: "autoeq:oratory1990/over-ear/Alpha Model 1",
          name: "Alpha Model 1",
          source: "oratory1990",
          originKind: "autoeq",
          indexItem: SAMPLE_INDEX[0],
          form: "over-ear",
          colorIndex: 0,
          targetId: "builtin:hp_neutral",
          visible: defaultSeriesVisibility(),
          useActiveEq: false,
          rawCurve: CURVE_A,
          loading: false,
          error: null,
          fittedBands: null,
          fitting: false,
          fitError: null,
        },
      ],
    });

    const slots = buildToolsViewSlots("compare");
    renderNode(
      <>
        {slots.toolbar}
        {slots.stage}
        {slots.inspector}
      </>
    );

    // Forrás mindig látszik
    expect(byTestId("hpc-source-0").textContent).toBe("Forrás: AutoEq · mérte: oratory1990");

    // Javítás nélkül nincs EQ és Kiegyenlített sor (még tiltva sem!)
    expect(queryTestId("hpc-legend-0-eq")).toBeNull();
    expect(queryTestId("hpc-legend-0-equalized")).toBeNull();

    // Hiba sor létezik (van cél), de alapból KI
    const errChk = byTestId<HTMLInputElement>("hpc-legend-0-error");
    expect(errChk.checked).toBe(false);

    // Jelölőnégyzet valóban kapcsolja a görbét
    const rawChk = byTestId<HTMLInputElement>("hpc-legend-0-raw");
    expect(rawChk.checked).toBe(true);
    clickEl(rawChk);
    expect(useCompareStore.getState().items[0]!.visible["hp-raw"]).toBe(false);
    expect(byTestId<HTMLInputElement>("hpc-legend-0-raw").checked).toBe(false);

    // Cél eltávolítása -> cél és hiba sor eltűnik
    setControlValue(byTestId<HTMLSelectElement>("select-hpc-item-target-0"), "");
    expect(queryTestId("hpc-legend-0-target")).toBeNull();
    expect(queryTestId("hpc-legend-0-error")).toBeNull();

    // Simítás felirata a tényleges szélességet mondja (1/12–1/3 oktáv)
    expect(byTestId("hpc-smoothing").textContent).toContain("1/12–1/3");
    clickEl(byTestId("hpc-smoothing"));
    expect(useCompareStore.getState().smoothing).toBe(false);

    // Sávcímke-csík alapból BE és kapcsolható (mentődik aqulify_hpc_v1-be)
    expect(byTestId("hpc-band-label-strip")).toBeTruthy();
    // 5.2.1: a csík a vászonnal közös oszlopban van, a jelmagyarázat nem (különben a csík a jelmagyarázat fölé is kinyúlna)
    const strip = byTestId("hpc-band-label-strip");
    const main = byTestId("hpc-main");
    expect(strip.parentElement).toBe(main);
    expect(byTestId("hpc-canvas").closest('[data-testid="hpc-main"]')).toBe(main);
    expect(main.contains(byTestId("hpc-legend"))).toBe(false);
    expect(strip.contains(byTestId("hpc-legend"))).toBe(false);
    clickEl(byTestId("hpc-band-labels"));
    expect(queryTestId("hpc-band-label-strip")).toBeNull();
    const saved = JSON.parse(localStorage.getItem(COMPARE_STORAGE_KEY) || "{}") as { showBandLabels?: boolean };
    expect(saved.showBandLabels).toBe(false);

    // Függőleges tengely felirata mindhárom normalizálásnál a tényleges beállítást mondja
    expect(byTestId("hpc-yaxis-label").textContent).toBe("dB (200–4000 Hz átlaga = 0)");
    setControlValue(byTestId<HTMLSelectElement>("select-hpc-norm"), "1k");
    expect(byTestId("hpc-yaxis-label").textContent).toBe("dB (1 kHz = 0)");
    setControlValue(byTestId<HTMLSelectElement>("select-hpc-norm"), "500");
    expect(byTestId("hpc-yaxis-label").textContent).toBe("dB (500 Hz = 0)");

    expect(sendSpy).not.toHaveBeenCalled();
  });

  it("elnevezési szabály (hu és en): fejhallgató/fülhallgató nézetben sehol nem jelenik meg a „szoba” vagy „room” szó", () => {
    useCompareStore.setState({
      items: [
        {
          id: "autoeq:oratory1990/over-ear/Alpha Model 1",
          name: "Alpha Model 1",
          source: "oratory1990",
          originKind: "autoeq",
          indexItem: SAMPLE_INDEX[0],
          form: "over-ear",
          colorIndex: 0,
          targetId: "builtin:hp_neutral",
          visible: defaultSeriesVisibility(),
          useActiveEq: false,
          rawCurve: CURVE_A,
          loading: false,
          error: null,
          fittedBands: [{ type: 1, mode: 0, slope: 0, freq: 1000, gain: -2, q: 1, width: 4 }],
          fitting: false,
          fitError: null,
        },
      ],
    });

    for (const lang of ["hu", "en"] as const) {
      act(() => useAppStore.setState({ lang }));
      const slots = buildToolsViewSlots("compare");
      renderNode(
        <>
          {slots.toolbar}
          {slots.stage}
          {slots.inspector}
        </>
      );
      const text = (document.body.textContent ?? "").toLowerCase();
      expect(text, `nyelv=${lang}`).not.toContain("szoba");
      expect(text, `nyelv=${lang}`).not.toContain("room");
      unmountNode();
    }
  });

  it("az EQ „Cél” paneljéről a btn-eq-open-compare megnyitja az Eszközök › Összevetés oldalt", () => {
    act(() => useAppStore.setState({ activeView: "sound", toolsPage: "cards" }));
    renderNode(<EqTargetPopover />);
    clickEl(byTestId("btn-eq-target"));
    clickEl(byTestId("btn-eq-open-compare"));
    expect(useAppStore.getState().activeView).toBe("tools");
    expect(useAppStore.getState().toolsPage).toBe("compare");
    expect(sendSpy).not.toHaveBeenCalled();
  });
});
