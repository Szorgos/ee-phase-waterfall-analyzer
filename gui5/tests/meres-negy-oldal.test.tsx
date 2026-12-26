/**
 * A Mérés négy oldala az elfogadott terv szerint (Eredmény, Elemzés, Lecsengés, Szobarajz), a valódi komponenseken és a
 * valódi store-on át. A fixture-ek a motor válaszai (`fixtures/room-analysis/`), a zaj-vagy-zenges teszt mérése.
 * Ellenőrzi: a fejlécsorban a lépések és a négy oldal; minden korábbi nézet elérhető az Elemzés vagy a Lecsengés oldalon;
 * a Frekvenciamenet alatt a spektrogram a görbe frekvenciatartományával kér; a Lecsengés oldal egymás mellett adja a
 * spektrogramot és a vízesést; az Eszközök kártyáján a jelvény csak tárolt mérésből jelenik meg; a Szobarajz három kártya.
 */
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisSpectrogramResult, ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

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

import { ROOM_CURVE_CHART_ID } from "@/components/dialogs/RoomCurveCanvas";
import { useChartPrefs } from "@/components/chart/chartPrefs";
import { EXCESS_COMMON_CAP } from "@/dsp/excessCommon";
import { buildRoomResultView, sideDeviation } from "@/dsp/roomResultView";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { buildToolsViewSlots } from "@/views/ToolsView";
import { effectivePage, MEASURE_PAGES, useMeasureStore, visiblePages } from "@/views/measure/measureStore";
import { ALL_VIEWS, pageOfView, pageViews } from "@/views/measure/measureViews";
import { openMeasureView } from "@/views/measure/navigation";
import { fmtDb } from "@/views/measure/roomFormat";
import { click, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const fx = <T,>(n: string): T => JSON.parse(fs.readFileSync(path.resolve(__dirname, "fixtures/room-analysis", n), "utf8")) as T;
const SPEC = fx<AnalysisSpectrogramResult>("spectrogram_left.json");
const RESULT = fx<MeasurementResultMessage>("noise_result.json");
const POINT = SPEC.point_id;
const ALL_CAPS = ["library", "room_analysis", "room_phase", "room_resonances", "room_spectrogram", "sub_align"];
const CSS = fs.readFileSync(path.resolve(process.cwd(), "src/styles/views/meres.css"), "utf8");

type Req = Extract<ClientMessage, { type: "analysis_request"; point_id: number }>;
const reqs = () => sent.filter((m) => m.type === "analysis_request") as Req[];
const pressed = (id: string) => q(id)?.getAttribute("aria-pressed");

function setRoom(patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) {
  useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } }));
}

let container: HTMLDivElement;
let root: Root;

beforeAll(loadI18nAndRo);
beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  useChartPrefs.setState({ hidden: {}, table: {}, zoom: {} });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useSystemStore.setState({ activeModal: null });
  useDspStore.setState({ caps: ALL_CAPS });
  setRoom({
    result: { ...RESULT, channel: "left" },
    pointCount: 1,
    points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: true }],
    analysis: {},
    measureError: null,
    sweepRunning: false,
    pointsSyncing: false,
    applied: false,
  });
  resetMeasure("response");
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});
afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("A nézetek két oldalra kerültek, egy sem maradt el", () => {
  it("minden nézet pontosan egy oldalon van; a Lecsengés sorrendje: spektrogram, vízesés, zaj vagy zengés, utózengés", () => {
    const caps = [...ALL_CAPS, EXCESS_COMMON_CAP];
    const analysis = pageViews("analysis", caps);
    const decay = pageViews("decay", caps);
    expect(decay).toEqual(["spectrogram", "csd", "noise", "acoustics"]);
    expect(analysis).toEqual(["response", "phase", "group_delay", "fdw", "excess_common", "etc", "step"]);
    expect([...analysis, ...decay].sort()).toEqual([...ALL_VIEWS].sort());
    for (const v of analysis) expect(pageOfView(v), v).toBe("analysis");
    for (const v of decay) expect(pageOfView(v), v).toBe("decay");
    expect(MEASURE_PAGES).toEqual(["result", "analysis", "decay", "plan", "subalign", "archive"]);
  });

  it("régi motornál (nincs elemzés) a Lecsengés oldal nem látszik, és a tárolt választás az Elemzésre esik vissza", () => {
    expect(visiblePages(["library"])).toEqual(["result", "analysis", "plan"]);
    expect(effectivePage("decay", ["library"])).toBe("analysis");
    expect(effectivePage("decay", ["library", "room_analysis"])).toBe("decay");
    expect(effectivePage("plan", ["library"])).toBe("plan");
    // egyetlen nézetre állított Lecsengés, de a nézetet a motor nem tudja: a Frekvenciamenet (Elemzés) nyílik
    expect(effectivePage("decay", ["library", "room_analysis"], "noise")).toBe("analysis");
    expect(effectivePage("decay", ["library", "room_analysis"], "csd")).toBe("decay");
  });

  it("a nézet a saját oldalát is hozza; az oldal a legutóbbi nézetére tér vissza", () => {
    const s = () => useMeasureStore.getState();
    act(() => s().setView("etc"));
    expect(s().page).toBe("analysis");
    act(() => s().setView("acoustics"));
    expect([s().page, s().decaySplit]).toEqual(["decay", false]);
    act(() => s().setPage("analysis"));
    expect(s().view).toBe("etc");
    act(() => s().setPage("decay"));
    expect(s().view).toBe("acoustics");
    // az Eredmény és a Szobarajz a nézethez nem nyúl
    act(() => s().setPage("plan"));
    expect(s().view).toBe("acoustics");
  });

  it("a nézetnyitó: nézet nélkül az Eredmény, lecsengés-nézettel a Lecsengés, kért oldallal a kért oldal nyílik", () => {
    const s = () => useMeasureStore.getState();
    act(() => openMeasureView());
    expect(s().page).toBe("result");
    act(() => openMeasureView("csd"));
    expect([s().page, s().view]).toEqual(["decay", "csd"]);
    act(() => openMeasureView("response", POINT, "result"));
    expect([s().page, s().view, s().selectedPointId]).toEqual(["result", "response", POINT]);
    act(() => openMeasureView("phase"));
    expect([s().page, s().view]).toEqual(["analysis", "phase"]);
  });
});

describe("Fejlécsor: lépések, négy oldal, Új mérés", () => {
  it("a lépések és az oldalválasztó minden oldalon a fejlécsorban vannak; a színpadon nincs belőlük másolat", () => {
    renderMeasure(root);
    const bar = q("meas-toolbar")!;
    // A „Mérések” külön gomb, nem fül (meresek-tara.test.tsx)
    for (const page of MEASURE_PAGES.filter((p) => p !== "archive")) {
      click(q(`btn-meas-page-${page}`));
      expect(q("meas-pages")!.getAttribute("data-page")).toBe(page);
      expect(pressed(`btn-meas-page-${page}`)).toBe("true");
      expect(document.querySelectorAll('[data-testid="res-steps"]')).toHaveLength(1);
      expect(bar.contains(q("res-steps"))).toBe(true);
      expect(bar.contains(q(`btn-meas-page-${page}`))).toBe(true);
      expect(bar.contains(q("btn-meas-new"))).toBe(true);
      expect(q("meas-back")).not.toBeNull();
    }
    expect([...bar.querySelectorAll(".aq-meas-pages button")].map((b) => b.textContent)).toEqual(["Eredmény", "Elemzés", "Lecsengés", "Szobarajz", "Mélynyomó"]);
  });

  it("a lépés állapota a tárolt mérésből jön; az eredménye a gomb hozzáférhető szövegében és buboréksúgójában olvasható", () => {
    renderMeasure(root);
    expect(q("res-step-measure")!.hasAttribute("data-done")).toBe(true);
    expect(q("res-step-correct")!.hasAttribute("data-done")).toBe(false);
    expect(q("res-step-correct")!.hasAttribute("data-next")).toBe(true);
    expect(q("btn-res-step-measure")!.textContent).toContain("1 mérési pont");
    expect(q("btn-res-step-measure")!.getAttribute("title")).toBe("1 mérési pont");
    click(q("btn-res-step-level"));
    expect(useSystemStore.getState().activeModal).toBe("roomCorrection");
    expect(useToolsStore.getState().room.step).toBe(2);
  });
});

describe("Elemzés: a görbe alatt a spektrogram, közös frekvenciatengellyel", () => {
  it("a Frekvenciamenet alatt ott a spektrogram; a kérése a görbe teljes tartományával megy", () => {
    renderMeasure(root);
    expect(pressed("btn-meas-page-analysis")).toBe("true");
    expect(q("meas-views")!.querySelectorAll("button")).toHaveLength(6);
    expect(q("meas-stage")!.getAttribute("data-view")).toBe("response");
    expect(reqs().map((r) => r.kind)).toEqual(["spectrogram"]);
    expect(reqs()[0]).toMatchObject({ point_id: POINT, f_min: 20, f_max: 20000 });
    // a spektrogram a saját kártyájában áll, a görbe kártyája alatt (kártya nem áll kártyában)
    const cards = [...q("meas-stage")!.children].filter((c) => c.classList.contains("aq-card"));
    expect(cards.length).toBeGreaterThanOrEqual(2);
    expect(cards[0]!.contains(q("room-curve-canvas-wrap"))).toBe(true);
    expect(cards[0]!.querySelector(".aq-card")).toBeNull();
  });

  it("a görbe nagyított frekvenciatartománya a spektrogram kérésébe is átmegy", () => {
    act(() => useChartPrefs.setState({ zoom: { [ROOM_CURVE_CHART_ID]: { x: [40, 400], y: null } } }));
    renderMeasure(root);
    expect(reqs()[0]).toMatchObject({ kind: "spectrogram", f_min: 40, f_max: 400 });
  });

  it("más nézet alatt, impulzusválasz vagy képesség nélkül nincs spektrogram, és kérés sem megy érte", () => {
    resetMeasure("etc");
    renderMeasure(root);
    expect(reqs().map((r) => r.kind)).toEqual(["etc"]);
    act(() => root.unmount());
    root = createRoot(container);
    sent.length = 0;
    setRoom({ points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: false }], analysis: {} });
    resetMeasure("response");
    renderMeasure(root);
    expect(reqs()).toHaveLength(0);
    act(() => root.unmount());
    root = createRoot(container);
    setRoom({ points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: true }], analysis: {} });
    useDspStore.setState({ caps: ALL_CAPS.filter((c) => c !== "room_spectrogram") });
    renderMeasure(root);
    expect(reqs()).toHaveLength(0);
  });
});

describe("Lecsengés: spektrogram és vízesés egymás mellett, alatta az ajánlás", () => {
  it("alapból az „Egymás mellett” elrendezés nyílik; a fülekkel egy-egy nézet teljes szélességben", () => {
    act(() => useMeasureStore.setState({ decaySplit: true }));
    renderMeasure(root);
    click(q("btn-meas-page-decay"));
    expect(q("meas-decay")).not.toBeNull();
    expect(q("meas-stage")).toBeNull();
    expect(pressed("btn-meas-decay-both")).toBe("true");
    expect([...q("meas-views")!.querySelectorAll("button")].map((b) => b.textContent)).toEqual([
      "Egymás mellett",
      "Spektrogram",
      "Vízesés",
      "Zaj vagy zengés",
      "Utózengési idők",
    ]);
    const pair = q("meas-decay")!.querySelector(".aq-meas-pair")!;
    expect(pair.children).toHaveLength(2);
    // egyszerre egy kérés megy; az első a bal oldali képé
    expect(reqs().map((r) => r.kind)).toEqual(["spectrogram"]);

    click(q("meas-view-acoustics"));
    expect(q("meas-decay")).toBeNull();
    expect(q("meas-stage")!.getAttribute("data-view")).toBe("acoustics");
    expect(useMeasureStore.getState().decaySplit).toBe(false);
    expect(pressed("btn-meas-decay-both")).toBe("false");
    click(q("btn-meas-decay-both"));
    expect(q("meas-decay")).not.toBeNull();
    expect(useMeasureStore.getState().decaySplit).toBe(true);
  });

  it("az elrendezés megjegyződik (a nézet többi beállításával együtt)", () => {
    act(() => useMeasureStore.getState().setPref("decaySplit", false));
    expect(JSON.parse(localStorage.getItem("aqulify_measure_view")!).decaySplit).toBe(false);
    act(() => useMeasureStore.getState().setPref("decaySplit", true));
    expect(JSON.parse(localStorage.getItem("aqulify_measure_view")!).decaySplit).toBe(true);
  });
});

describe("Eszközök kártyája: a jelvény csak tárolt mérésből", () => {
  const renderTools = () => act(() => root.render(<>{buildToolsViewSlots("cards").stage}</>));

  it("mérés nélkül nincs jelvény; méréssel ugyanazt a két számot írja, mint az Eredmény oldal", () => {
    setRoom({ result: null, points: [], pointCount: 0 });
    useAppStore.setState({ toolsPage: "cards" });
    renderTools();
    expect(q("tool-room-dev")).toBeNull();

    const result = { ...RESULT, channel: "left" } as MeasurementResultMessage;
    act(() => setRoom({ result, resultAt: Date.now() }));
    const dev = sideDeviation(buildRoomResultView(result, false)!, "both");
    if (dev) {
      expect(q("tool-room-dev")!.textContent).toBe(`${fmtDb(dev.before, "hu")} → ${fmtDb(dev.after, "hu")} dB`);
      expect(q("tool-room-dev")!.getAttribute("title")).toContain(fmtDb(dev.after, "hu"));
    } else expect(q("tool-room-dev")).toBeNull();
    // a fixture mérésének van célgörbéje és sávja: a jelvénynek meg kell jelennie
    expect(dev).not.toBeNull();
  });
});

describe("Szobarajz: három kártya, a működés a régi", () => {
  it("rajz, beállítások és számított görbe külön kártyán; a megjegyzés a görbe kártyáján", () => {
    renderMeasure(root);
    click(q("btn-meas-page-plan"));
    const plan = q("meas-page-plan")!;
    const cards = [...plan.querySelectorAll(".aq-roomplan > .aq-card")];
    expect(cards.map((c) => c.className.match(/aq-roomplan-(draw|set|curve)/)?.[1])).toEqual(["draw", "set", "curve"]);
    for (const c of cards) expect(c.querySelector(".aq-card")).toBeNull();
    expect(plan.querySelector(".aq-roomplan-curve")!.contains(q("meas-plan-note"))).toBe(true);
    expect(plan.querySelector(".aq-roomplan-set")!.contains(q("room-plan-num-width"))).toBe(true);
    // a tervből kimaradt elemek nincsenek benne; a „Panelhelyek” kapcsolót a tulajdonos 2026-12-25-én jóváhagyta
    expect(plan.textContent!.replace("Panelhelyek", "")).not.toMatch(/Panel|Ferde tető|Szomszéd szoba/);
  });
});

describe("CSS: kerek kártyák egyforma réssel", () => {
  it("a színpad oszlopa és a kártyapár a keret rését használja; a fejlécsor nem kártya", () => {
    const rule = (sel: string) => {
      const i = CSS.indexOf(`${sel} {`);
      expect(i, sel).toBeGreaterThanOrEqual(0);
      return CSS.slice(i, CSS.indexOf("}", i));
    };
    expect(rule(".aq-meas-col")).toContain("gap: var(--frame-gap");
    expect(rule(".aq-meas-pair")).toContain("gap: var(--frame-gap");
    expect(rule(".aq-roomplan")).toContain("gap: var(--frame-gap");
    expect(rule(".aq-meas-bar")).not.toMatch(/background|border|box-shadow/);
    expect(CSS).not.toMatch(/backdrop-filter|https?:/);
  });
});
