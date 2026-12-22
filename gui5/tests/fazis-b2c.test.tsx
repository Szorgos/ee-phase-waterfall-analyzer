/**
 * B2c: a Közös fázis inspektor-részei a valódi `MeasureInspector`-ban, a motor VALÓDI `excess_common` kimenetén
 * (`fixtures/excess-common-b1.json`):
 *  - az összegzés a motor `correctable` listája; üresen „Nincs javítható sáv”, és nem „javítható”;
 *  - a kihagyás-sor „a N. pont nélkül nem áll meg” (sorszámmal), soha „hibás”;
 *  - 3 pontnál a szigorú-próba sor, 4-nél nincs (összecsukott emlékeztető);
 *  - a „Mérés hozzáadása…” a párbeszédablakot hozzáadás módban nyitja;
 *  - a felső határ váltása új kérést küld az új `band_hi`-vel;
 *  - a súgó a három állapotot és az okokat mondja; régi motornál a Fázis súgója kimondja, hogy nincs közös fázis;
 *  - angolul nincs magyar szöveg; minden új kulcs minden nyelven megvan, azonos változókkal.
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

import { EXCESS_COMMON_CAP, excessCommonKey, excessCommonRequest, type ExcessCommonEntry } from "@/dsp/excessCommon";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { useMeasureStore } from "@/views/measure/measureStore";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { loadI18nAndRo, resetMeasure } from "./measureHarness";

type Case = "b13a" | "b13b" | "b13c" | "b14" | "b15" | "b15hi";
const FX = JSON.parse(fs.readFileSync(path.resolve(__dirname, "fixtures/excess-common-b1.json"), "utf8")) as Record<
  Case,
  AnalysisExcessCommonResult
>;
const tt = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);
const byTestId = (id: string) => document.querySelector<HTMLElement>(`[data-testid="${id}"]`);

function pts(ids: number[], over: Partial<MeasurementPointSummary> = {}): MeasurementPointSummary[] {
  return ids.map((id) => ({ id, snr_db: 40, peak_db: -6, channel: "left", has_ir: true, ...over }));
}

function putResult(res: AnalysisExcessCommonResult, ids: number[], bandHi = 500) {
  const request = excessCommonRequest("left", ids, bandHi);
  const entry: ExcessCommonEntry = {
    req: "x1",
    request,
    status: "ok",
    result: { ...res, point_ids: ids, channel: "left" },
    error: null,
    at: Date.now(),
  };
  act(() =>
    useToolsStore.setState((s) => ({
      room: { ...s.room, excessCommon: { ...s.room.excessCommon, [excessCommonKey(request)]: entry } },
    }))
  );
}

function setPoints(points: MeasurementPointSummary[]) {
  act(() =>
    useToolsStore.setState((s) => ({
      room: { ...s.room, points, pointCount: points.length, loadedFromFile: false, pointsSyncing: false },
    }))
  );
}

beforeAll(loadI18nAndRo);

let host: HTMLDivElement;
let root: Root;
const render = (withStage = false) =>
  act(() =>
    root.render(
      withStage ? (
        <>
          <MeasureStage />
          <MeasureInspector />
        </>
      ) : (
        <MeasureInspector />
      )
    )
  );

beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  resetMeasure("excess_common");
  useMeasureStore.setState({ commonBandHi: 500, settingsOpen: false, helpOpen: false });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_phase", EXCESS_COMMON_CAP] });
  useSystemStore.setState({ activeModal: null });
  useToolsStore.setState((s) => ({
    room: { ...s.room, result: null, points: [], pointCount: 0, analysis: {}, excessCommon: {}, sweepRunning: false },
  }));
  vi.stubGlobal("ResizeObserver", class { observe() {} disconnect() {} });
  vi.stubGlobal("matchMedia", (query: string) => ({ matches: false, media: query, addEventListener() {}, removeEventListener() {} }));
  vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockReturnValue(null);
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

describe("B2c: összegzés és kihagyás-sor", () => {
  it("a javítható sávok a motor `correctable` listájából, a tartományokkal", () => {
    const res = FX.b13a;
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    render();
    const text = byTestId("common-insp-summary")!.textContent!;
    expect(res.correctable.length).toBe(2);
    expect(text.startsWith(tt("phase.common.insp.corr", { n: 2, list: "" }).replace(/: $/, ""))).toBe(true);
    for (const [lo, hi] of res.correctable) expect(text).toContain(tt("phase.common.bands.range", { lo: Math.round(lo), hi: Math.round(hi) }));
  });

  it("üres `correctable`: „Nincs javítható sáv”, és nem „javítható sáv:”", () => {
    const res = { ...FX.b14, correctable: [] as [number, number][] };
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    render();
    const text = byTestId("common-insp-summary")!.textContent!;
    expect(text).toBe(tt("phase.common.insp.none"));
    expect(text).toBe("Nincs javítható sáv");
    expect(text).not.toMatch(/javítható sáv:/);
  });

  it("a kihagyás-sor a pontlista sorszámával mondja: „a N. pont nélkül nem áll meg”, soha „hibás”", () => {
    const res = FX.b13a;
    expect(res.loo_ok).toBe(false);
    expect(res.loo_fail_ids!.length).toBeGreaterThan(0);
    // A pontazonosítók eltérnek a sorszámtól: a felirat a sorszámot mondja
    const ids = res.point_ids.map((id) => id + 100);
    const failNos = res.loo_fail_ids!.map((id) => res.point_ids.indexOf(id) + 1);
    setPoints(pts(ids));
    putResult({ ...res, loo_fail_ids: res.loo_fail_ids!.map((id) => id + 100) }, ids);
    render();
    const loo = byTestId("common-insp-loo")!.textContent!;
    expect(loo).toContain("nélkül nem áll meg");
    for (const n of failNos) expect(loo).toContain(`${n}.`);
    expect(loo).not.toMatch(/hibás/i);
    expect(byTestId("common-insp-points")!.textContent).toContain("1.");
  });

  it("`loo_ok`: a kihagyás-sor azt mondja, hogy minden pont nélkül megáll", () => {
    const res = { ...FX.b14, loo_ok: true, loo_fail_ids: [] };
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    render();
    expect(byTestId("common-insp-loo")!.textContent).toBe(tt("phase.common.insp.loo", { text: tt("phase.common.loo.ok") }));
  });
});

describe("B2c: szórás-kérés a pontok száma szerint", () => {
  it("3 pont: ott a szigorú-próba sor; 4 pontnál nincs, helyette összecsukott emlékeztető", () => {
    setPoints(pts([1, 2, 3]));
    render();
    expect(byTestId("common-spread-strict")?.textContent).toBe(tt("phase.common.spread.strict"));
    expect(byTestId("common-spread-reminder")).toBeNull();
    setPoints(pts([1, 2, 3, 4]));
    expect(byTestId("common-spread-strict")).toBeNull();
    const rem = byTestId("common-spread-reminder");
    expect(rem?.tagName).toBe("DETAILS");
    expect((rem as HTMLDetailsElement).open).toBe(false);
    expect(rem?.textContent).toContain(tt("phase.common.spread.reminder"));
  });

  it("0 pont: ábra és „Új mérés…”; 2 pont: ábra és „Mérés hozzáadása…”", () => {
    render();
    expect(byTestId("common-spread-figure")).not.toBeNull();
    expect(byTestId("common-spread-new")?.textContent).toBe(tt("phase.common.btn.new"));
    setPoints(pts([1, 2]));
    expect(byTestId("common-spread-figure")).not.toBeNull();
    expect(byTestId("common-spread-add")?.textContent).toBe(tt("phase.common.btn.add"));
    expect(byTestId("common-insp-empty")?.textContent).toBe(tt("phase.common.insp.needPoints", { n: 3 }));
  });

  it("a „Mérés hozzáadása…” a mérés párbeszédablakát hozzáadás módban nyitja (a meglévő pontokhoz fűz)", () => {
    const prepare = vi.fn();
    const setStep = vi.fn();
    act(() => useToolsStore.setState({ prepareNextPoint: prepare, setRoomStep: setStep }));
    setPoints(pts([1, 2, 3]));
    render();
    act(() => byTestId("common-spread-add")!.click());
    expect(prepare).toHaveBeenCalledTimes(1);
    expect(setStep).not.toHaveBeenCalled();
    expect(useSystemStore.getState().activeModal).toBe("roomCorrection");
  });
});

describe("B2c: a vizsgált sáv felső határa", () => {
  it("a Nézet beállításai fejléce „Felső határ: 500 Hz”; váltásra új kérés megy az új `band_hi`-vel", () => {
    setPoints(pts([1, 2, 3, 4]));
    render(true);
    const req0 = sent.filter((m) => m.type === "analysis_request");
    expect(req0.length).toBe(1);
    expect(req0[0]).toMatchObject({ kind: "excess_common", band_hi: 500 });
    expect(byTestId("meas-sec-settings")?.textContent).toContain(tt("phase.common.bandHi.summary", { hz: "500 Hz" }));
    act(() => byTestId("meas-sec-settings-toggle")!.click());
    const sel = byTestId("common-band-hi") as HTMLSelectElement;
    expect([...sel.options].map((o) => o.value)).toEqual(["500", "1000", "2000", "5000"]);
    expect(sel.options[0]!.textContent).toContain(tt("phase.common.bandHi.default", { hz: "500 Hz" }));
    expect(sel.options[1]!.textContent).toContain("kísérleti");
    act(() => {
      sel.value = "2000";
      sel.dispatchEvent(new Event("change", { bubbles: true }));
    });
    const req = sent.filter((m) => m.type === "analysis_request");
    expect(req.length).toBe(2);
    expect(req[1]).toMatchObject({ kind: "excess_common", point_ids: [1, 2, 3, 4], band_lo: 20, band_hi: 2000 });
    expect(useMeasureStore.getState().commonBandHi).toBe(2000);
    expect(JSON.parse(localStorage.getItem("aqulify_measure_view")!).commonBandHi).toBe(2000);
  });

  it("a tárolt érték csak a négy lehetőség egyike lehet (ismeretlen helyett 500)", async () => {
    const { readMeasurePrefs } = await import("@/views/measure/measureStore");
    localStorage.setItem("aqulify_measure_view", JSON.stringify({ commonBandHi: 1234 }));
    expect(readMeasurePrefs().commonBandHi).toBe(500);
    localStorage.setItem("aqulify_measure_view", JSON.stringify({ commonBandHi: 5000 }));
    expect(readMeasurePrefs().commonBandHi).toBe(5000);
  });
});

describe("B2c: súgó és nyelvek", () => {
  it("a súgó a három állapotot, az okokat és a „csak kijelzés” mondatot mondja", () => {
    act(() => useMeasureStore.setState({ helpOpen: true }));
    render();
    const help = byTestId("meas-help")!.textContent!;
    for (const k of ["correctable", "nothing", "notCorrectable", "o1", "o2", "o3", "o4", "o5", "o6", "display"])
      expect(help).toContain(tt(`phase.common.help.${k}`));
  });

  it("régi motornál (nincs `room_phase_common`) a Fázis nézet súgója kimondja, hogy a közös fázis itt nincs", () => {
    useDspStore.setState({ caps: ["library", "room_analysis", "room_phase"] });
    act(() => useMeasureStore.setState({ view: "phase", helpOpen: true }));
    render();
    expect(byTestId("meas-help")!.textContent).toContain(tt("phase.common.help.noCap"));
    expect(byTestId("meas-sec-common")).toBeNull();
  });

  it("angolul az inspektorban nincs magyar szöveg", () => {
    act(() => useAppStore.setState({ lang: "en" }));
    act(() => useMeasureStore.setState({ helpOpen: true, settingsOpen: true }));
    const res = FX.b13a;
    setPoints(pts(res.point_ids));
    putResult(res, res.point_ids);
    render();
    const text = byTestId("meas-inspector")!.textContent!;
    expect(text).toContain("Common phase");
    expect(text).toContain("leaving out one point at a time");
    expect(text).not.toMatch(/[őűŐŰáéíóöúüÁÉÍÓÖÚÜ]/);
    expect(text).not.toMatch(/nélkül|javítható|pont\b|Felső/);
  });

  it("minden új B2c-kulcs minden nyelven megvan, hu és en saját szöveggel, azonos változókkal", () => {
    const dir = path.resolve(__dirname, "../../i18n/gui");
    const hu = JSON.parse(fs.readFileSync(path.join(dir, "hu.json"), "utf8")) as Record<string, string>;
    const en = JSON.parse(fs.readFileSync(path.join(dir, "en.json"), "utf8")) as Record<string, string>;
    const keys = Object.keys(hu).filter((k) =>
      /^phase\.common\.(insp|spread|fig|bandHi|help)\./.test(k)
    );
    expect(keys.length).toBeGreaterThanOrEqual(35);
    const vars = (s: string) => [...s.matchAll(/\{(\w+)\}/g)].map((m) => m[1]).sort().join(",");
    for (const f of fs.readdirSync(dir).filter((x) => x.endsWith(".json"))) {
      const raw = fs.readFileSync(path.join(dir, f), "utf8");
      expect(raw.includes("\r\n"), f).toBe(true);
      const d = JSON.parse(raw) as Record<string, string>;
      for (const k of keys) {
        expect(typeof d[k], `${f} ${k}`).toBe("string");
        expect(vars(d[k]!), `${f} ${k}`).toBe(vars(hu[k]!));
      }
    }
    for (const k of keys) {
      if (k === "phase.common.fig.scale") continue;
      expect(en[k], k).not.toBe(hu[k]);
      expect(en[k]!, k).not.toMatch(/[őűáéíóöúü]/);
    }
  });
});
