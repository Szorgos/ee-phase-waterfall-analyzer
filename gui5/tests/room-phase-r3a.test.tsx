/**
 * R3a felület: fázis, csoportkésleltetés, minimál- és többletfázis, frekvenciafüggő ablak (FDW), minimálfázisú IR.
 * A fixture-ek (`tests/fixtures/room-analysis/{phase,group_delay,min_phase,excess,fdw}_left.json`) a valódi motor
 * (`aqulify-engine`, 47899-es elszigetelt példány) `analysis_result` válaszai egy digitális hurokban végzett mérésből
 * (elszigetelt PipeWire null-kimenet, `keep_ir`); nem kézzel írt adatok.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type {
  AnalysisFdwResult,
  AnalysisGroupDelayResult,
  AnalysisMinExcessResult,
  AnalysisPhaseResult,
  ClientMessage,
} from "@/ws/protocol";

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

const downloads: { name: string; bytes: Uint8Array }[] = [];
vi.mock("@/dsp/roomIrExport", async (orig) => {
  const real = await orig<typeof import("@/dsp/roomIrExport")>();
  return {
    ...real,
    triggerBinaryDownload: (name: string, bytes: Uint8Array) => downloads.push({ name, bytes }),
  };
});

import { RoomAnalysisPanel } from "@/components/dialogs/RoomAnalysisPanel";
import { RoomIrPanel } from "@/components/dialogs/RoomIrPanel";
import { buildAeirFrame, type DecodedIr } from "@/dsp/irBinary";
import { analysisKey, curveValues, robustRange, wrapDeg } from "@/dsp/roomAnalysis";
import { measExportStem, parseMeasIrTag } from "@/dsp/roomIrExport";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";

const FIX = path.resolve(__dirname, "fixtures/room-analysis");
function fx<T>(name: string): T {
  return JSON.parse(fs.readFileSync(path.join(FIX, name), "utf8")) as T;
}
const PHASE = fx<AnalysisPhaseResult>("phase_left.json");
const GD = fx<AnalysisGroupDelayResult>("group_delay_left.json");
const MIN = fx<AnalysisMinExcessResult>("min_phase_left.json");
const EXCESS = fx<AnalysisMinExcessResult>("excess_left.json");
const FDW = fx<AnalysisFdwResult>("fdw_left.json");
const POINT = PHASE.point_id;
const FIXTURE_BY_KIND: Record<string, object> = {
  phase: PHASE,
  group_delay: GD,
  min_phase: MIN,
  excess: EXCESS,
  fdw: FDW,
};

type AnalysisReq = Extract<ClientMessage, { type: "analysis_request" }>;
const analysisReqs = () => sent.filter((m): m is AnalysisReq => m.type === "analysis_request");
const lastReq = () => analysisReqs().at(-1)!;

function setRoom(patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) {
  useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } }));
}

function toArrayBuffer(u8: Uint8Array): ArrayBuffer {
  return u8.buffer.slice(u8.byteOffset, u8.byteOffset + u8.byteLength) as ArrayBuffer;
}
function frame(name: string): ArrayBuffer {
  const a = new Float32Array(480);
  a[0] = 1;
  const ir: DecodedIr = { name, sr: 48000, channels: [a], frames: a.length };
  return toArrayBuffer(buildAeirFrame(ir));
}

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
});

beforeEach(() => {
  sent.length = 0;
  downloads.length = 0;
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_phase"] });
  setRoom({
    channel: "left",
    result: { channel: "left", point_count: 1 } as never,
    pointCount: 1,
    points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: true }],
    analysis: {},
    measureError: null,
    sweepRunning: false,
    appendNextPoint: false,
    irBusy: null,
    irError: null,
    irSaved: {},
    irDroppedPointId: null,
  });
});

describe("R3a: a fixture-ek a motor dokumentált alakját követik", () => {
  it("közös rács, egyező tömbhosszak, null csak érvénytelen ponton", () => {
    for (const r of [PHASE, GD, MIN, EXCESS, FDW]) {
      expect(r.type).toBe("analysis_result");
      expect(r.sr).toBe(48000);
      expect(r.f.length).toBeGreaterThan(400);
      for (let i = 1; i < r.f.length; i++) expect(r.f[i]!).toBeGreaterThan(r.f[i - 1]!);
    }
    expect(PHASE.ph.length).toBe(PHASE.f.length);
    expect(PHASE.ph_unwrap.length).toBe(PHASE.f.length);
    expect(PHASE.db.length).toBe(PHASE.f.length);
    expect(GD.gd_ms.length).toBe(GD.f.length);
    expect(MIN.ph.length).toBe(MIN.f.length);
    expect(EXCESS.gd_ms.length).toBe(EXCESS.f.length);
    expect(FDW.win_ms.length).toBe(FDW.f.length);
    expect(FDW.cycles).toBe(15);
    for (const v of PHASE.ph) if (v !== null) expect(Math.abs(v)).toBeLessThanOrEqual(180);
  });

  it("digitális hurok: a többletfázis 100 Hz–15 kHz között kicsi, az FDW-ablak 15 ciklus", () => {
    EXCESS.f.forEach((f, i) => {
      const v = EXCESS.ph[i];
      if (f >= 100 && f <= 15000 && v !== null && v !== undefined) expect(Math.abs(v)).toBeLessThan(10);
    });
    FDW.f.forEach((f, i) => {
      const w = FDW.win_ms[i]!;
      const nominal = (15 / f) * 1000;
      // a JSON `f` kerekített, ezért relatív tűrés; rövid IR-nél az ablak az IR végéig tart (csak rövidebb lehet)
      expect(w).toBeLessThanOrEqual(nominal * 1.001);
      if (f >= 200) expect(Math.abs(w / nominal - 1)).toBeLessThan(1e-3);
    });
  });
});

describe("R3a: kérések és párosítás a tárolóban", () => {
  it("fázisfajták: ablak csak ha > 0; FDW: ciklus; a kulcs a beállítást is tartalmazza; az R1 fajták érintetlenek", () => {
    const st = useToolsStore.getState();
    st.requestRoomAnalysis(POINT, "left", "phase");
    expect(lastReq()).toMatchObject({ kind: "phase", point_id: POINT, channel: "left" });
    expect("window_ms" in lastReq()).toBe(false);
    expect("cycles" in lastReq()).toBe(false);
    expect(useToolsStore.getState().room.analysis[`${POINT}:left:phase-w0`]?.status).toBe("pending");

    st.requestRoomAnalysis(POINT, "left", "excess", "octave", { windowMs: 100 });
    expect(lastReq()).toMatchObject({ kind: "excess", window_ms: 100 });
    expect(analysisKey(POINT, "left", "excess", "octave", { windowMs: 100 })).toBe(`${POINT}:left:excess-w100`);

    st.requestRoomAnalysis(POINT, "left", "fdw", "octave", { cycles: 30, windowMs: 100 });
    expect(lastReq()).toMatchObject({ kind: "fdw", cycles: 30 });
    expect("window_ms" in lastReq()).toBe(false);
    expect(useToolsStore.getState().room.analysis[`${POINT}:left:fdw-c30`]?.status).toBe("pending");

    st.requestRoomAnalysis(POINT, "left", "etc", "octave", { cycles: 30, windowMs: 100 });
    expect("cycles" in lastReq()).toBe(false);
    expect("window_ms" in lastReq()).toBe(false);
  });

  it("a válasz `req` szerint a saját kulcsára kerül", () => {
    useToolsStore.getState().requestRoomAnalysis(POINT, "left", "min_phase");
    act(() => useToolsStore.getState().ingestServerMessage({ ...MIN, req: lastReq().req } as never));
    const e = useToolsStore.getState().room.analysis[`${POINT}:left:min_phase-w0`]!;
    expect(e.status).toBe("ok");
    expect(e.result?.kind).toBe("min_phase");
  });

  it("görbeértékek: csomagolt / kibontott fázis, csoportkésleltetés; a skála a kiugrásokat levágja", () => {
    const w = curveValues("phase", "measured", PHASE, false)!;
    const u = curveValues("phase", "measured", PHASE, true)!;
    expect(w).toEqual(PHASE.ph);
    expect(u).toEqual(PHASE.ph_unwrap);
    expect(curveValues("group_delay", "excess", EXCESS, false)).toEqual(EXCESS.gd_ms);
    // a minimál- és a többletfázis csomagolva is ±180° közé esik
    for (const v of curveValues("phase", "min", MIN, false)!) if (v !== null) expect(Math.abs(v)).toBeLessThanOrEqual(180);
    expect(wrapDeg(190)).toBeCloseTo(-170, 9);
    expect(wrapDeg(-540)).toBeCloseTo(-180, 9);
    // 200 rendes érték (0..9) és egy kiugrás: a 2–98 %-os tartomány a kiugrást levágja; a null kimarad
    const series = [...Array.from({ length: 200 }, (_, i) => i % 10), 1e6, null];
    const [lo, hi] = robustRange([series], [-1, 1], 0.5);
    expect(hi).toBeLessThan(20);
    expect(lo).toBeLessThanOrEqual(0);
    // a GD-fixture-en is véges, értelmes tartomány jön
    const [glo, ghi] = robustRange([GD.gd_ms], [-1, 1], 0.5);
    expect(Number.isFinite(glo) && Number.isFinite(ghi) && ghi - glo >= 0.5).toBe(true);
  });
});

describe("R3a: minimálfázisú IR a tárolóban", () => {
  it("a keret neve: a `:min_phase` utótag a változat; más utótag nem fogadható el", () => {
    expect(parseMeasIrTag("aqmeas:3:left:min_phase")).toEqual({ pointId: 3, channel: "left", variant: "min_phase" });
    expect(parseMeasIrTag("aqmeas:3:left")).toEqual({ pointId: 3, channel: "left" });
    expect(parseMeasIrTag("aqmeas:3:left:other")).toBeNull();
    expect(measExportStem(3, "left", "min_phase")).toBe("aqulify_room_p3_left_minphase");
  });

  it("WAV: `variant` megy ki; csak a minimálfázisú keret töltődik le, `_minphase` névvel", () => {
    useToolsStore.getState().runMeasurementIrOp(3, "left", "wav", 1, "min_phase");
    expect(sent.at(-1)).toEqual({ type: "measurement_ir_get", point_id: 3, channel: "left", variant: "min_phase" });
    expect(useToolsStore.getState().room.irBusy).toBe("3:left:min_phase:wav");
    useToolsStore.getState().ingestBinary(frame("aqmeas:3:left"));
    expect(downloads).toHaveLength(0);
    useToolsStore.getState().ingestBinary(frame("aqmeas:3:left:min_phase"));
    expect(downloads).toHaveLength(1);
    expect(downloads[0]!.name).toBe("aqulify_room_p3_left_minphase.wav");
    expect(useToolsStore.getState().room.irBusy).toBeNull();
  });

  it("mentés: a válasz `variant` szerint a minimálfázisú kulcsra kerül, a mért IR-é érintetlen", () => {
    useToolsStore.getState().runMeasurementIrOp(3, "left", "save", 1, "min_phase");
    const req = sent.at(-1) as Record<string, unknown>;
    expect(req).toMatchObject({ type: "measurement_ir_save", point_id: 3, channel: "left", variant: "min_phase" });
    expect(String(req.name)).toContain("minimálfázisú");
    useToolsStore.getState().ingestServerMessage({
      type: "measurement_ir_saved",
      point_id: 3,
      channel: "left",
      variant: "min_phase",
      id: "00112233445566aa",
      sr: 48000,
      frames: 96000,
      existed: false,
    });
    const room = useToolsStore.getState().room;
    expect(room.irSaved["3:left:min_phase"]).toBeTruthy();
    expect(room.irSaved["3:left"]).toBeUndefined();
    expect(room.irBusy).toBeNull();
  });

  it("a változat hibája a változat sorához kerül; szövegexport a változatra nem megy ki", () => {
    useToolsStore.getState().runMeasurementIrOp(3, "left", "save", 1, "min_phase");
    useToolsStore.getState().ingestServerMessage({
      type: "measurement_error",
      step_id: "ir_save",
      error: "ANALYSIS_FAILED",
      point_id: 3,
      channel: "left",
      variant: "min_phase",
      message: "",
    });
    expect(useToolsStore.getState().room.irError).toEqual({ key: "3:left:min_phase", code: "ANALYSIS_FAILED" });
    const n = sent.length;
    useToolsStore.getState().runMeasurementIrOp(3, "left", "txt", 1, "min_phase");
    expect(sent.length).toBe(n);
    expect(useToolsStore.getState().room.irBusy).toBeNull();
  });

  it("a minimálfázisú művelet hosszabb időt kap (a motor számol), mint a sima IR-művelet", () => {
    vi.useFakeTimers();
    try {
      useToolsStore.getState().runMeasurementIrOp(3, "left", "wav", 1, "min_phase");
      vi.advanceTimersByTime(30000);
      expect(useToolsStore.getState().room.irBusy).toBe("3:left:min_phase:wav");
      vi.advanceTimersByTime(31000);
      expect(useToolsStore.getState().room.irBusy).toBeNull();
      expect(useToolsStore.getState().room.irError).toEqual({ key: "3:left:min_phase", code: "TIMEOUT" });
    } finally {
      vi.useRealTimers();
    }
  });
});

describe("R3a: a panelek a valódi komponensek, a motor valódi válaszaival", () => {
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
  const click = (el: HTMLElement | null) => {
    expect(el).not.toBeNull();
    act(() => {
      el!.dispatchEvent(new MouseEvent("click", { bubbles: true }));
    });
  };
  const choose = (el: HTMLElement | null, value: string) => {
    expect(el).not.toBeNull();
    act(() => {
      (el as HTMLSelectElement).value = value;
      el!.dispatchEvent(new Event("change", { bubbles: true }));
    });
  };
  /** Az utolsó n kérésre a fajtájának megfelelő fixture-t válaszolja (a saját `req`-jével). */
  const deliverLast = (n: number) => {
    const reqs = analysisReqs().slice(-n);
    act(() => {
      for (const r of reqs) useToolsStore.getState().ingestServerMessage({ ...FIXTURE_BY_KIND[r.kind], req: r.req } as never);
    });
  };

  it("régi motor (nincs room_phase): nincs fázisfül és nincs minimálfázisú IR-sor", () => {
    useDspStore.setState({ caps: ["library", "room_analysis"] });
    act(() => root.render(<><RoomAnalysisPanel /><RoomIrPanel /></>));
    expect(q("room-an-tab-acoustics")).not.toBeNull();
    expect(q("room-an-tab-phase")).toBeNull();
    expect(q("room-an-tab-fdw")).toBeNull();
    expect(q(`room-ir-min-${POINT}-left`)).toBeNull();
    expect(q(`btn-room-ir-wav-${POINT}-left`)).not.toBeNull();
  });

  it("Fázis fül: alapból mért + minimálfázis, egy gomb két kérést küld; a vászon a válaszokból rajzol", () => {
    act(() => root.render(<RoomAnalysisPanel />));
    click(q("room-an-tab-phase"));
    expect(q("room-an-curve-measured")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("room-an-curve-min")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("room-an-curve-excess")?.getAttribute("aria-pressed")).toBe("false");
    expect(q("room-an-wrapped")?.getAttribute("aria-pressed")).toBe("true");
    click(q("btn-room-an-run"));
    expect(analysisReqs().map((r) => r.kind)).toEqual(["phase", "min_phase"]);
    expect(q("btn-room-an-run")?.getAttribute("aria-busy")).toBe("true");
    expect(q("room-phase-canvas")).toBeNull();

    deliverLast(2);
    expect(q("room-phase-canvas")).not.toBeNull();
    expect(q("room-an-status")?.textContent).toContain("megérkezett");
    expect(q("room-an-phase-note")).not.toBeNull();

    // a többletfázis bekapcsolása: a futtatás csak az új görbéhez kell, a régi eredmény marad
    click(q("room-an-curve-excess"));
    click(q("btn-room-an-run"));
    expect(analysisReqs().slice(-3).map((r) => r.kind)).toEqual(["phase", "min_phase", "excess"]);
    deliverLast(3);
    expect(q("room-phase-canvas")).not.toBeNull();
    click(q("room-an-unwrapped"));
    expect(q("room-an-unwrapped")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("room-phase-canvas")).not.toBeNull();
  });

  it("ha minden görbe ki van kapcsolva, a felirat szól és a gomb nem kér", () => {
    act(() => root.render(<RoomAnalysisPanel />));
    click(q("room-an-tab-phase"));
    click(q("room-an-curve-measured"));
    click(q("room-an-curve-min"));
    expect(q("room-an-status")?.textContent).toContain("Válassz legalább egy görbét");
    expect((q("btn-room-an-run") as HTMLButtonElement).disabled).toBe(true);
  });

  it("ablak: a választott hossz a kérésben és a megjegyzésben is megjelenik", () => {
    act(() => root.render(<RoomAnalysisPanel />));
    click(q("room-an-tab-phase"));
    choose(q("room-an-window"), "100");
    click(q("btn-room-an-run"));
    expect(analysisReqs().map((r) => r.window_ms)).toEqual([100, 100]);
    deliverLast(2);
    expect(q("room-an-phase-note")?.textContent).toContain("100 ms-os ablak");
  });

  it("Csoportkésleltetés fül: alapból a mért görbe; a minimál görbe a minimálfázis fajtát kéri", () => {
    act(() => root.render(<RoomAnalysisPanel />));
    click(q("room-an-tab-group_delay"));
    expect(q("room-an-curve-min")?.getAttribute("aria-pressed")).toBe("false");
    expect(q("room-an-wrapped")).toBeNull();
    click(q("room-an-curve-min"));
    click(q("btn-room-an-run"));
    expect(analysisReqs().map((r) => r.kind)).toEqual(["group_delay", "min_phase"]);
    deliverLast(2);
    expect(q("room-gd-canvas")).not.toBeNull();
    expect(q("room-an-phase-note")?.textContent).toContain("csoportkésleltetés nagyot ugorhat");
  });

  it("FDW fül: a ciklusszám a kérésben; két vászon és a megjegyzés az 1 kHz-es ablakkal", () => {
    act(() => root.render(<RoomAnalysisPanel />));
    click(q("room-an-tab-fdw"));
    expect((q("room-an-cycles") as HTMLSelectElement).value).toBe("15");
    choose(q("room-an-cycles"), "30");
    click(q("btn-room-an-run"));
    expect(lastReq()).toMatchObject({ kind: "fdw", cycles: 30 });
    choose(q("room-an-cycles"), "15");
    expect(q("room-fdw-mag-canvas")).toBeNull();
    click(q("btn-room-an-run"));
    expect(lastReq()).toMatchObject({ kind: "fdw", cycles: 15 });
    deliverLast(1);
    expect(q("room-fdw-mag-canvas")).not.toBeNull();
    expect(q("room-fdw-phase-canvas")).not.toBeNull();
    const note = q("room-an-fdw-note")?.textContent ?? "";
    expect(note).toContain("15 ciklus");
    expect(note).toContain("15.0 ms");
  });

  it("IR-panel: a minimálfázisú sorban mentés, betöltés és WAV van, szövegexport nincs", () => {
    act(() => root.render(<RoomIrPanel />));
    expect(q(`room-ir-min-${POINT}-left`)?.textContent).toContain("Minimálfázisú változat");
    expect(q(`btn-room-ir-save-min_phase-${POINT}-left`)).not.toBeNull();
    expect(q(`btn-room-ir-load-min_phase-${POINT}-left`)).not.toBeNull();
    expect(q(`btn-room-ir-wav-min_phase-${POINT}-left`)).not.toBeNull();
    expect(q(`btn-room-ir-txt-min_phase-${POINT}-left`)).toBeNull();
    expect(q(`btn-room-ir-txt-${POINT}-left`)).not.toBeNull();

    click(q(`btn-room-ir-wav-min_phase-${POINT}-left`));
    expect(sent.at(-1)).toMatchObject({ type: "measurement_ir_get", variant: "min_phase", point_id: POINT });
    expect(q(`btn-room-ir-wav-min_phase-${POINT}-left`)?.textContent).toContain("Számol");
    act(() => {
      useToolsStore.getState().ingestServerMessage({
        type: "measurement_error",
        step_id: "ir_get",
        error: "BUSY",
        point_id: POINT,
        channel: "left",
        variant: "min_phase",
        message: "",
      });
    });
    expect(q(`room-ir-error-min_phase-${POINT}-left`)).not.toBeNull();
    expect(q(`room-ir-error-${POINT}-left`)).toBeNull();
  });
});
