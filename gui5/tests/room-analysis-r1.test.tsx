/**
 * R1 felület: a szobaakusztikai elemzések a valódi store-on és a valódi panelen át.
 * A fixture-ek (`tests/fixtures/room-analysis/*.json`) a valódi motor (`aqulify-engine`) `analysis_result`
 * válaszai egy digitális hurokban végzett mérésből (elszigetelt PipeWire, `keep_ir`); nem kézzel írt adatok.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage } from "@/ws/protocol";
import type {
  AnalysisAcousticsResult,
  AnalysisCsdResult,
  AnalysisEtcResult,
  AnalysisStepResult,
} from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sent: ClientMessage[] = [];
let sendOk = true;
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sent.push(msg);
    return sendOk;
  },
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
}));

import { decayText } from "@/dsp/roomAnalysis";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { click, q, renderMeasure, resetMeasure } from "./measureHarness";

const FIX = path.resolve(__dirname, "fixtures/room-analysis");
function fx<T>(name: string): T {
  return JSON.parse(fs.readFileSync(path.join(FIX, name), "utf8")) as T;
}
const ACOUSTICS_OCT = fx<AnalysisAcousticsResult>("acoustics_octave_left.json");
const ACOUSTICS_THIRD = fx<AnalysisAcousticsResult>("acoustics_third_left.json");
const ETC = fx<AnalysisEtcResult>("etc_left.json");
const STEP = fx<AnalysisStepResult>("step_left.json");
const CSD = fx<AnalysisCsdResult>("csd_left.json");
const POINT = ACOUSTICS_OCT.point_id;

function lastReq(): Extract<ClientMessage, { type: "analysis_request" }> {
  const m = [...sent].reverse().find((x) => x.type === "analysis_request");
  return m as Extract<ClientMessage, { type: "analysis_request" }>;
}

function reply<T extends { req?: string }>(res: T, req: string): T {
  return { ...res, req };
}

function setRoom(patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) {
  useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } }));
}

beforeAll(() => {
  // A fordítás forrása a generált gui_i18n.js (mint az alkalmazásban); a jsdom nem ad ResizeObserver-t.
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
});

beforeEach(() => {
  sent.length = 0;
  sendOk = true;
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useDspStore.setState({ caps: ["library", "room_analysis"] });
  setRoom({
    channel: "both",
    result: { channel: "both", point_count: 1 } as never,
    pointCount: 1,
    points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: true }],
    analysis: {},
    measureError: null,
    sweepRunning: false,
    appendNextPoint: false,
  });
});

describe("R1: az elemzés kérése és a válaszok párosítása a tárolóban", () => {
  it("a kérés a motor `analysis_request` alakját küldi; a sáv csak az utózengésnél megy", () => {
    const st = useToolsStore.getState();
    st.requestRoomAnalysis(POINT, "left", "acoustics", "third");
    const a = lastReq();
    expect(a).toMatchObject({ type: "analysis_request", point_id: POINT, channel: "left", kind: "acoustics", bands: "third" });
    expect(a.req).toMatch(/^[A-Za-z0-9_-]{1,32}$/);
    st.requestRoomAnalysis(POINT, "left", "etc");
    expect("bands" in lastReq()).toBe(false);
    expect(lastReq().kind).toBe("etc");
  });

  it("számolás közben a gomb nem küld újat; a válasz `req` szerint párosul, idegen `req` nem kerül be", () => {
    const st = useToolsStore.getState();
    st.requestRoomAnalysis(POINT, "left", "acoustics", "octave");
    const n = sent.length;
    st.requestRoomAnalysis(POINT, "left", "acoustics", "octave");
    expect(sent.length).toBe(n);
    const key = `${POINT}:left:acoustics-octave`;
    expect(useToolsStore.getState().room.analysis[key]?.status).toBe("pending");

    useToolsStore.getState().ingestServerMessage(reply(ACOUSTICS_OCT, "idegen-kerdes") as never);
    expect(useToolsStore.getState().room.analysis[key]?.status).toBe("pending");

    useToolsStore.getState().ingestServerMessage(reply(ACOUSTICS_OCT, lastReq().req!) as never);
    const e = useToolsStore.getState().room.analysis[key]!;
    expect(e.status).toBe("ok");
    expect(e.result?.kind).toBe("acoustics");
    expect((e.result as AnalysisAcousticsResult).items.length).toBe(8);
  });

  it("az elemzés hibája az elemzés mellé kerül; a mérés hibája (measureError, sweepRunning) érintetlen", () => {
    useToolsStore.getState().requestRoomAnalysis(POINT, "left", "csd");
    const req = lastReq().req!;
    setRoom({ sweepRunning: true });
    useToolsStore.getState().ingestServerMessage({
      type: "measurement_error",
      step_id: "analysis_csd",
      error: "IR_NOT_FOUND",
      point_id: POINT,
      channel: "left",
      kind: "csd",
      req,
      message: "",
    });
    const room = useToolsStore.getState().room;
    expect(room.analysis[`${POINT}:left:csd`]).toMatchObject({ status: "error", error: "IR_NOT_FOUND" });
    expect(room.measureError).toBeNull();
    expect(room.sweepRunning).toBe(true);
  });

  it("`req` nélküli hiba a függő, egyező kérést találja el; a nem függőt nem bántja", () => {
    useToolsStore.getState().requestRoomAnalysis(POINT, "left", "acoustics", "octave");
    useToolsStore.getState().requestRoomAnalysis(POINT, "right", "etc");
    useToolsStore.getState().ingestServerMessage({
      type: "measurement_error",
      step_id: "analysis_acoustics",
      error: "UNAUTHORIZED",
      point_id: POINT,
      channel: "left",
      kind: "acoustics",
      message: "",
    });
    const a = useToolsStore.getState().room.analysis;
    expect(a[`${POINT}:left:acoustics-octave`]).toMatchObject({ status: "error", error: "UNAUTHORIZED" });
    expect(a[`${POINT}:right:etc`]?.status).toBe("pending");
  });

  it("ha a kérés nem ment el (nincs kapcsolat), hibakód jelenik meg, nem marad függő", () => {
    sendOk = false;
    useToolsStore.getState().requestRoomAnalysis(POINT, "left", "step");
    expect(useToolsStore.getState().room.analysis[`${POINT}:left:step`]).toMatchObject({
      status: "error",
      error: "NOT_SENT",
    });
  });

  it("a motor nem válaszol → időtúllépés hibakóddal", () => {
    vi.useFakeTimers();
    try {
      useToolsStore.getState().requestRoomAnalysis(POINT, "left", "etc");
      vi.advanceTimersByTime(61000);
      expect(useToolsStore.getState().room.analysis[`${POINT}:left:etc`]).toMatchObject({
        status: "error",
        error: "TIMEOUT",
      });
    } finally {
      vi.useRealTimers();
    }
  });

  it("új (nem hozzáfűzött) mérés törli az elemzéseket; hozzáfűzött megtartja; törölt pont elemzése eltűnik", () => {
    const st = useToolsStore.getState();
    st.requestRoomAnalysis(POINT, "left", "acoustics", "octave");
    useToolsStore.getState().ingestServerMessage(reply(ACOUSTICS_OCT, lastReq().req!) as never);
    expect(Object.keys(useToolsStore.getState().room.analysis).length).toBe(1);

    setRoom({ appendNextPoint: true });
    useToolsStore.getState().startMeasurement();
    expect(Object.keys(useToolsStore.getState().room.analysis).length).toBe(1);

    useToolsStore.getState().ingestServerMessage({
      type: "measurement_points_updated",
      point_count: 1,
      points: [{ id: POINT + 5, snr_db: 40, peak_db: -10, has_ir: true }],
    });
    expect(Object.keys(useToolsStore.getState().room.analysis).length).toBe(0);

    setRoom({ appendNextPoint: false });
    st.requestRoomAnalysis(POINT + 5, "left", "etc");
    useToolsStore.getState().startMeasurement();
    expect(Object.keys(useToolsStore.getState().room.analysis).length).toBe(0);
  });
});

describe("R1 (F3): az elemzések a Mérés nézetben, a valódi komponensekkel és a motor valódi válaszaival", () => {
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

  const reqs = () => sent.filter((m) => m.type === "analysis_request");
  const deliver = (res: { kind: string }) => {
    const req = lastReq().req!;
    act(() => {
      useToolsStore.getState().ingestServerMessage({ ...(res as object), req } as never);
    });
  };

  it("ha a motor nem tud elemezni, az Idő / Lecsengés / Utózengés csoport nem látszik, és kérés sem megy", () => {
    useDspStore.setState({ caps: ["library"] });
    resetMeasure("acoustics");
    renderMeasure(root);
    expect(q("meas-view-response")).not.toBeNull();
    expect(q("meas-view-etc")).toBeNull();
    expect(q("meas-view-step")).toBeNull();
    // a Lecsengés oldal (vízesés, utózengés) gombja sem látszik, és a tárolt oldal az Elemzésre esik vissza
    expect(q("btn-meas-page-decay")).toBeNull();
    expect(q("btn-meas-page-analysis")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("meas-stage")?.getAttribute("data-view")).toBe("response");
    expect(reqs()).toHaveLength(0);
  });

  it("ha nincs kapcsolat, a grafikon helyén ez áll, és kérés nem megy", () => {
    useAppStore.setState({ connectionPhase: "disconnected" });
    resetMeasure("acoustics");
    renderMeasure(root);
    expect(q("room-an-acoustics-chart-state")?.getAttribute("data-state")).toBe("blocked");
    expect(q("room-an-acoustics-chart-state")?.textContent).toContain("nincs kapcsolat");
    expect(reqs()).toHaveLength(0);
  });

  it("ha nincs megőrzött impulzusválasz, a felirat ezt mondja, és kérés nem megy", () => {
    setRoom({ points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: false }] });
    resetMeasure("etc");
    renderMeasure(root);
    expect(q("room-etc-canvas-state")?.textContent).toContain("megőrzött impulzusválasz");
    expect(reqs()).toHaveLength(0);
  });

  it("utózengés: a nézet magától kér, „Számolás…”, majd a táblázat a motor értékeit mutatja, a nem számolható cella „–”", () => {
    resetMeasure("acoustics");
    renderMeasure(root);
    expect(reqs()).toHaveLength(1);
    expect(lastReq()).toMatchObject({ kind: "acoustics", bands: "octave", point_id: POINT, channel: "left" });
    expect(q("meas-status")?.textContent).toContain("Számolás");
    expect(q("room-an-acoustics-chart-state")?.getAttribute("data-state")).toBe("loading");

    deliver(ACOUSTICS_OCT);
    const table = q("room-an-acoustics")!;
    expect(table).not.toBeNull();
    // 1 szélessávú + 8 oktávsáv sor
    expect(table.querySelectorAll("tbody tr").length).toBe(9);
    const row1k = q("room-an-row-1000")!;
    const band1k = ACOUSTICS_OCT.items.find((b) => b.fc === 1000)!;
    expect(row1k.querySelector("th")?.textContent).toContain("1k");
    const cells = [...row1k.querySelectorAll("td")].map((c) => c.textContent);
    expect(cells[0]).toBe(decayText(band1k.edt) ?? "–");
    expect(cells[1]).toBe(decayText(band1k.t20) ?? "–");
    expect(cells[2]).toBe(decayText(band1k.t30) ?? "–");
    expect(cells[3]).toBe(band1k.c50 === null ? "–" : band1k.c50.toFixed(1));
    expect(cells[6]).toBe(band1k.ts_ms === null ? "–" : band1k.ts_ms.toFixed(0));
    // minden olyan időcella, amelynek a státusza nem „ok”, „–”-t kap (nincs kitalált szám)
    for (const b of ACOUSTICS_OCT.items) {
      const tds = [...q(`room-an-row-${b.fc}`)!.querySelectorAll("td")].map((c) => c.textContent);
      (["edt", "t20", "t30"] as const).forEach((k, i) => {
        if (b[k].status !== "ok") expect(tds[i]).toBe("–");
      });
    }
    expect(q("meas-status")?.textContent).toMatch(/Kész · frissítve \d\d:\d\d/);
    // nem kér újra, ami megvan
    expect(reqs()).toHaveLength(1);
  });

  it("harmadoktáv: 24 sáv, külön kulcson; a visszaváltás a megvan eredményt mutatja, új kérés nélkül", () => {
    resetMeasure("acoustics");
    renderMeasure(root);
    deliver(ACOUSTICS_OCT);
    click(q("room-an-bands-third"));
    expect(q("room-an-bands-third")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("room-an-acoustics")).toBeNull();
    expect(lastReq().bands).toBe("third");
    deliver(ACOUSTICS_THIRD);
    expect(q("room-an-acoustics")!.querySelectorAll("tbody tr").length).toBe(25);
    const n = reqs().length;
    click(q("room-an-bands-octave"));
    expect(q("room-an-acoustics")!.querySelectorAll("tbody tr").length).toBe(9);
    expect(reqs()).toHaveLength(n);
  });

  it("ETC, lépésválasz, vízesés: a nézet a megfelelő fajtát kéri és a saját vásznát rajzolja", () => {
    resetMeasure("response");
    renderMeasure(root);
    expect(reqs()).toHaveLength(0);
    click(q("meas-view-etc"));
    expect(q("meas-view-etc")?.getAttribute("aria-pressed")).toBe("true");
    expect(lastReq().kind).toBe("etc");
    deliver(ETC);
    expect(q("room-etc-canvas")).not.toBeNull();
    expect(q("room-an-peaks")?.textContent).toContain("ms");

    click(q("meas-view-step"));
    expect(lastReq().kind).toBe("step");
    deliver(STEP);
    expect(q("room-step-canvas")).not.toBeNull();

    click(q("btn-meas-page-decay"));
    click(q("meas-view-csd"));
    expect(q("btn-meas-page-decay")?.getAttribute("aria-pressed")).toBe("true");
    expect(lastReq().kind).toBe("csd");
    deliver(CSD);
    expect(q("room-csd-canvas")).not.toBeNull();
    expect(q("room-an-csd-note")?.textContent).toContain(`${CSD.db.length} szelet`);
  });

  it("hiba a grafikon helyén, kódja szerinti szöveggel; az „Újra” sorban újrakér, ismeretlen kódnál a kód látszik", () => {
    resetMeasure("csd");
    renderMeasure(root);
    expect(lastReq().kind).toBe("csd");
    const n = reqs().length;
    act(() => {
      useToolsStore.getState().ingestServerMessage({
        type: "measurement_error",
        step_id: "analysis_csd",
        error: "BUSY",
        point_id: POINT,
        channel: "left",
        kind: "csd",
        req: lastReq().req,
        message: "",
      });
    });
    expect(q("room-an-error")?.textContent).toContain("elemzési sora tele van");
    // hiba után magától nem kér újra (a hiba megjelenése utáni rendereléskor sem)
    expect(reqs()).toHaveLength(n);
    click(q("room-csd-canvas-retry"));
    expect(reqs()).toHaveLength(n + 1);
    expect(lastReq().kind).toBe("csd");
    act(() => {
      useToolsStore.getState().ingestServerMessage({
        type: "measurement_error",
        step_id: "analysis_csd",
        error: "KITALALT_KOD",
        point_id: POINT,
        channel: "left",
        kind: "csd",
        req: lastReq().req,
        message: "",
      });
    });
    expect(q("room-an-error")?.textContent).toContain("KITALALT_KOD");
  });
});

describe("R1: a fixture-ek a motor dokumentált alakját követik", () => {
  it("az `analysis_result` közös mezői és a fajták tömbjei", () => {
    for (const r of [ACOUSTICS_OCT, ACOUSTICS_THIRD, ETC, STEP, CSD]) {
      expect(r.type).toBe("analysis_result");
      expect(r.point_id).toBeGreaterThan(0);
      expect(r.sr).toBe(48000);
    }
    expect(ACOUSTICS_THIRD.items.length).toBe(24);
    expect(ETC.db.length).toBeGreaterThan(10);
    expect(STEP.v.length).toBeGreaterThan(10);
    expect(CSD.db.length).toBe(CSD.t_ms.length);
    expect(CSD.db[0]!.length).toBe(CSD.f.length);
  });
});
