/**
 * J1: a Mérés nézet ne kérjen elemzést olyan pontra, amelynek az impulzusválasza nincs meg a motorban
 * (újracsatlakozás és betöltött mentés), és a hibaüzenet a valódi okot mondja.
 * A valódi tároló (`useToolsStore`) és a valódi Mérés-komponensek (`MeasureToolbar`, `MeasureStage`, `MeasureInspector`)
 * futnak valódi motorüzenetekkel és fixture-rel (`tests/fixtures/room-analysis/etc_left.json`).
 */
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisEtcResult, ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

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

import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { click, clickAsync, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const ETC = JSON.parse(
  fs.readFileSync(path.resolve(__dirname, "fixtures/room-analysis/etc_left.json"), "utf8")
) as AnalysisEtcResult;

const FREQS = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];
const BANDS = [{ type: "PK", freq: 100, gain: -4, q: 2 }];

function measResult(
  points: Array<{ id: number; snr_db?: number; has_ir?: boolean }>,
  extra: Partial<MeasurementResultMessage> = {}
): MeasurementResultMessage {
  return {
    type: "measurement_result",
    channel: "left",
    freqs: FREQS,
    measured_dbs: FREQS.map((_, i) => i - 5),
    target_dbs: FREQS.map(() => 0),
    corrected_dbs: FREQS.map(() => 0),
    bands: BANDS,
    delay_ms: 0,
    inverted: false,
    snr_db: 40,
    point_count: points.length,
    points: points.map((p) => ({ id: p.id, snr_db: p.snr_db ?? 40, peak_db: -10, has_ir: p.has_ir ?? true })),
    ...extra,
  } as unknown as MeasurementResultMessage;
}

const analysisReqs = () => sent.filter((m) => m.type === "analysis_request");
const recomputeReqs = () => sent.filter((m) => m.type === "measurement_recompute");
const lastAnalysisReq = () => analysisReqs().at(-1) as Extract<ClientMessage, { type: "analysis_request" }> | undefined;
const ingest = (m: unknown) => act(() => useToolsStore.getState().ingestServerMessage(m as never));

beforeAll(loadI18nAndRo);

let container: HTMLDivElement;
let root: Root;

beforeEach(() => {
  sent.length = 0;
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_phase"] });
  // Tiszta tárolóállapot (belső időzítőket, függő elemzéseket és az egyszeri IR_NOT_FOUND őrt is alapra állítja)
  act(() => useToolsStore.getState().clearMeasurementPoints());
  sent.length = 0;
  resetMeasure("etc");
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("J1: elavult impulzusválaszok és újracsatlakozás", () => {
  it("1. mérés → újracsatlakozás → szinkron NO_POINTS: has_ir false, gyorsítótár üres, nincs analysis_request, „nincs IR” látszik", async () => {
    // Friss 1 pontos mérés a motorból, sikeres ETC elemzéssel
    ingest(measResult([{ id: 1, has_ir: true }]));
    renderMeasure(root);
    expect(analysisReqs()).toHaveLength(1);
    const req1 = lastAnalysisReq()!.req!;
    ingest({ ...ETC, point_id: 1, req: req1 });
    expect(useToolsStore.getState().room.analysis["1:left:etc"]?.status).toBe("ok");
    expect(q("room-etc-canvas")).not.toBeNull();

    // Újracsatlakozás egy újraindult (üres) motorhoz
    sent.length = 0;
    act(() => useToolsStore.getState().syncMeasurementPoints());
    expect(recomputeReqs()).toEqual([{ type: "measurement_recompute" }]);
    // Újracsatlakozáskor a gyorsítótár azonnal ürül, és szinkron közben sem megy ki kérés az elavult pontra
    expect(useToolsStore.getState().room.analysis).toEqual({});
    expect(analysisReqs()).toHaveLength(0);

    // Az új motorban nincs pont: NO_POINTS válasz
    ingest({ type: "measurement_error", step_id: "analysis", error: "NO_POINTS", message: "" });
    const room = useToolsStore.getState().room;
    expect(room.points).toHaveLength(1);
    expect(room.points[0]!.has_ir).toBe(false);
    expect(room.analysis).toEqual({});
    expect(room.result).not.toBeNull();
    expect(room.measureError).toBeNull();
    expect(analysisReqs()).toHaveLength(0);

    // A nézet „nincs IR” blokkolt állapotot mutat, nem hibát; a pont menüjében nincs IR-mentés
    expect(q("room-an-error")).toBeNull();
    expect(q("room-etc-canvas-state")?.getAttribute("data-state")).toBe("blocked");
    expect(q("room-etc-canvas-state")?.textContent).toContain("megőrzött impulzusválasz");
    await clickAsync(q("meas-point-menu-1"));
    expect(q("btn-room-ir-save-1-left")).toBeNull();
  });

  it("2. betöltött mentés has_ir: true ponttal: a pont has_ir: false lesz, nem megy ki analysis_request, és a betöltött felirat látszik", () => {
    const saved = measResult([{ id: 1, has_ir: true }]);
    act(() => useToolsStore.getState().loadSavedMeasurement(saved));
    renderMeasure(root);

    const room = useToolsStore.getState().room;
    expect(room.points[0]!.has_ir).toBe(false);
    expect(room.loadedFromFile).toBe(true);
    // Az eredeti mentett objektumot nem írta át
    expect(saved.points![0]!.has_ir).toBe(true);
    expect(analysisReqs()).toHaveLength(0);
    expect(q("room-an-error")).toBeNull();
    expect(q("room-etc-canvas-state")?.getAttribute("data-state")).toBe("blocked");
    expect(q("room-etc-canvas-state")?.textContent).toContain("A betöltött mérés nem tartalmaz impulzusválaszt");
  });

  it("3. hozzáfűzés újraindulás után: a régi 1:left:etc eredmény nem látszik az új 1-es pontnál", () => {
    // Motor A: 1-es pont + ETC gyorsítótárban (egyedi megkülönböztethető csúcsértékkel)
    ingest(measResult([{ id: 1, has_ir: true }]));
    renderMeasure(root);
    const oldReq = lastAnalysisReq()!.req!;
    const oldEtc: AnalysisEtcResult = {
      ...ETC,
      point_id: 1,
      peaks: [{ t_ms: 12.3, db: -9.9 }],
    };
    ingest({ ...oldEtc, req: oldReq });
    expect(q("room-an-peaks")?.textContent).toContain("12.3 ms");

    // Motor B újraindult → újracsatlakozás → NO_POINTS
    sent.length = 0;
    act(() => useToolsStore.getState().syncMeasurementPoints());
    ingest({ type: "measurement_error", step_id: "analysis", error: "NO_POINTS", message: "" });
    expect(useToolsStore.getState().room.analysis["1:left:etc"]).toBeUndefined();

    // Hozzáfűzött mérés indítása az új motoron: az új motor ismét 1-es id-t ad
    act(() => {
      useToolsStore.getState().prepareNextPoint();
      useToolsStore.getState().startMeasurement();
    });
    expect(sent.find((m) => m.type === "start_measurement")).toMatchObject({ append: true });
    sent.length = 0;

    ingest(measResult([{ id: 1, has_ir: true }]));
    // A régi „12.3 ms” eredmény NEM jelenhet meg; friss elemzési kérés megy ki az új 1-es pontra
    expect(q("room-an-peaks")).toBeNull();
    expect(analysisReqs()).toHaveLength(1);
    expect(lastAnalysisReq()).toMatchObject({ type: "analysis_request", point_id: 1, channel: "left", kind: "etc" });
    expect(useToolsStore.getState().room.analysis["1:left:etc"]?.status).toBe("pending");
  });

  it("4a. IR_NOT_FOUND elemzési válasz: pontosan egy újraszinkron megy ki, NO_POINTS után „nincs IR” látszik, nincs újabb kérés", () => {
    // Kétgörbés Fázis nézet (phase + min_phase): így az is látszik, hogy a 2. görbe sem megy ki az újraszinkron előtt
    resetMeasure("phase");
    ingest(measResult([{ id: 1, has_ir: true }]));
    renderMeasure(root);
    expect(analysisReqs()).toHaveLength(1);
    const req1 = lastAnalysisReq()!.req!;

    sent.length = 0;
    ingest({
      type: "measurement_error",
      step_id: "analysis_phase",
      error: "IR_NOT_FOUND",
      point_id: 1,
      channel: "left",
      kind: "phase",
      req: req1,
      message: "",
    });
    // Pontosan egy újraszinkron ment ki, és a második görbe (min_phase) nem indult el közben
    expect(recomputeReqs()).toHaveLength(1);
    expect(recomputeReqs()[0]).toEqual({ type: "measurement_recompute" });
    expect(analysisReqs()).toHaveLength(0);

    // A motor jelzi, hogy nincs pont: „nincs IR” állapot, nem hiba, és semmi újabb kérés
    ingest({ type: "measurement_error", step_id: "analysis", error: "NO_POINTS", message: "" });
    expect(useToolsStore.getState().room.points[0]!.has_ir).toBe(false);
    expect(q("room-an-error")).toBeNull();
    expect(q("room-phase-canvas-state")?.getAttribute("data-state")).toBe("blocked");
    expect(q("room-phase-canvas-state")?.textContent).toContain("megőrzött impulzusválasz");
    expect(analysisReqs()).toHaveLength(0);
    expect(recomputeReqs()).toHaveLength(1);
  });

  it("4b. IR_NOT_FOUND után ha a pont a motor szerint mégis IR-es maradt: marad a valódi hibaüzenet, és nincs második újraszinkron", () => {
    ingest(measResult([{ id: 1, has_ir: true }]));
    renderMeasure(root);
    const req1 = lastAnalysisReq()!.req!;

    sent.length = 0;
    ingest({
      type: "measurement_error",
      step_id: "analysis_etc",
      error: "IR_NOT_FOUND",
      point_id: 1,
      channel: "left",
      kind: "etc",
      req: req1,
      message: "",
    });
    expect(recomputeReqs()).toHaveLength(1);

    // A motor szerint a pont mégis IR-es: marad a hibaüzenet
    ingest(measResult([{ id: 1, has_ir: true }], { recomputed: true } as never));
    expect(q("room-an-error")).not.toBeNull();
    expect(q("room-an-error")?.textContent).toContain("nincs meg a motorban");
    expect(q("room-an-error")?.textContent).not.toContain("10 pont");
    expect(analysisReqs()).toHaveLength(0);

    // „Újra” gomb után újabb IR_NOT_FOUND érkezik ugyanarra a pontra: NEM indul újabb szinkronciklus
    click(q("room-etc-canvas-retry"));
    expect(analysisReqs()).toHaveLength(1);
    const req2 = lastAnalysisReq()!.req!;
    ingest({
      type: "measurement_error",
      step_id: "analysis_etc",
      error: "IR_NOT_FOUND",
      point_id: 1,
      channel: "left",
      kind: "etc",
      req: req2,
      message: "",
    });
    expect(recomputeReqs()).toHaveLength(1);
    expect(q("room-an-error")).not.toBeNull();
  });

  it("5. ugyanazon a motoron, újracsatlakozás nélkül: a friss pont elemzése ugyanúgy kimegy és megjelenik", () => {
    ingest(measResult([{ id: 1, has_ir: true }]));
    renderMeasure(root);
    expect(analysisReqs()).toHaveLength(1);
    expect(lastAnalysisReq()).toMatchObject({ type: "analysis_request", point_id: 1, channel: "left", kind: "etc" });

    ingest({ ...ETC, point_id: 1, req: lastAnalysisReq()!.req! });
    expect(q("room-etc-canvas")).not.toBeNull();
    expect(q("meas-status")?.textContent).toMatch(/Kész · frissítve \d\d:\d\d/);
    expect(analysisReqs()).toHaveLength(1);
  });

  it("6. pontlista érkezésekor (recomputed is) a kiesett és a has_ir: false pontok elemzése törlődik a gyorsítótárból", () => {
    ingest(measResult([{ id: 1, has_ir: true }, { id: 2, has_ir: true }, { id: 3, has_ir: true }]));
    const st = useToolsStore.getState();
    st.requestRoomAnalysis(1, "left", "etc");
    ingest({ ...ETC, point_id: 1, req: lastAnalysisReq()!.req! });
    st.requestRoomAnalysis(2, "left", "etc");
    ingest({ ...ETC, point_id: 2, req: lastAnalysisReq()!.req! });
    st.requestRoomAnalysis(3, "left", "etc");
    ingest({ ...ETC, point_id: 3, req: lastAnalysisReq()!.req! });
    expect(Object.keys(useToolsStore.getState().room.analysis).sort()).toEqual([
      "1:left:etc",
      "2:left:etc",
      "3:left:etc",
    ]);

    // 1-es pont IR-je eltűnt (has_ir: false), 3-as pont nincs a listában, 2-es maradt has_ir: true
    ingest(measResult([{ id: 1, has_ir: false }, { id: 2, has_ir: true }], { recomputed: true } as never));
    expect(Object.keys(useToolsStore.getState().room.analysis)).toEqual(["2:left:etc"]);
  });

  it("7. a feliratok (hu + en) a valódi okot mondják, a 10 pontos korlát csak a droppedNotice-ban szerepel", () => {
    for (const lang of ["hu", "en"] as const) {
      const anErr = translate(lang, "room.an.errNotFound");
      const irErr = translate(lang, "room.ir.errNotFound");
      const noIrLoaded = translate(lang, "room.an.noIrLoaded");
      const dropped = translate(lang, "room.ir.droppedNotice", { n: 1 });

      expect(anErr).not.toBe("room.an.errNotFound");
      expect(irErr).not.toBe("room.ir.errNotFound");
      expect(noIrLoaded).not.toBe("room.an.noIrLoaded");
      expect(anErr).not.toMatch(/\b10\b/);
      expect(irErr).not.toMatch(/\b10\b/);
      expect(dropped).toContain("10");
    }
  });
});
