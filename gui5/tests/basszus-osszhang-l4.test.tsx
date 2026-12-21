/**
 * Basszus-összhang L4: az ellenőrző összeg-mérés a valódi Mérés-inspektoron és tárolókon át (csak a WS-küldés van
 * kiváltva). Ellenőrzi: az összevetés számait (kézzel számolt értékekkel), a képességfeltételt, a kimenő
 * `start_measurement` alakját, hogy a tárolt mérési eredmény a nyers pontok csatornáját őrzi, a simítás
 * visszaállítását, a kiírt mért eltérést és a figyelmeztetést, valamint a hibát.
 * A motor oldalát (`channel: "sum"`, −6 dB, verify-kapu, finomítás nélkül) a `test_room l4` és a `test_core l4` méri.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisBassJointResult, BassJointModel, ClientMessage, EqBandPayload } from "@/ws/protocol";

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

import { BASS_JOINT_UNDO_STORAGE_KEY, compareSumCheck, interpLogDb } from "@/dsp/bassJoint";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useBassJointStore } from "@/store/bassJointStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { useMeasureStore } from "@/views/measure/measureStore";
import { VerifyPanel } from "@/views/measure/VerifyPanel";
import { RoomCurveCanvas } from "@/components/dialogs/RoomCurveCanvas";
import { VERIFY_SUM_STORAGE_KEY } from "@/store/toolsStore";
import { click, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const FREQ = [20, 30, 40, 60, 80, 120, 160, 250];
/** Az 1. pont (hallgatóhely) előrejelzése; a 2. pont ennél mindenhol 1 dB-lel magasabb (szórás: 0,5 dB). */
const PRED = [0, 1, -1, 0.5, 0, -0.5, 1, 0];
/** PRED szintre igazított RMS-e: sqrt(3,375 / 8) = 0,6495 dB. */
const PRED_RMS = Math.sqrt(3.375 / 8);

function model(): BassJointModel {
  const ch = (f0: number) => ({
    level_db: 0,
    max_boost_db: 2,
    above_band_max_db: 0.3,
    bands: [0, 1].map((i) => ({ type: 1, mode: 0, slope: 0, freq: f0 + 10 * i, gain: -3 - i, q: 4 })),
  });
  return {
    rms_before_db: 6.2,
    rms_after_db: 2.1,
    rms_together_before_db: 6.0,
    rms_together_after_db: 2.0,
    preamp_db: -2.5,
    q_max_used: 4,
    left: ch(40),
    right: ch(45),
    points: [
      { point_id: 1, before_db: PRED.map((v) => v + 5), after_db: PRED },
      { point_id: 2, before_db: PRED.map((v) => v + 6), after_db: PRED.map((v) => v + 1) },
    ],
    loo: { before_db: [6, 6.5], after_db: [3, 3.2], mean_change_db: -3.1, worst_change_db: -2.9, passed: true, restarts: 0 },
  };
}

function result(req = "bjx"): AnalysisBassJointResult {
  return {
    type: "analysis_result",
    kind: "bass_joint",
    req,
    point_id: 0,
    channel: "both",
    mode: "min_phase",
    chosen: "min_phase",
    sr: 48000,
    f_lo: 20,
    f_hi: 250,
    max_bands: 30,
    max_boost_db: 6,
    subsonic_hz: 0,
    mono_amount: 0,
    mono_freq_hz: 0,
    decramp: 0,
    current_eq_mode: 0,
    linear_eq_mode: 2,
    fir_spm_modelled: false,
    linear_kernel_rank: 0,
    linear_latency_samples: 0,
    linear_latency_ms: 0,
    point_ids: [1, 2],
    freq: FREQ,
    target_db: FREQ.map(() => 0),
    min_phase: model(),
    linear_phase: null,
    preamp_db: -2.5,
  } as AnalysisBassJointResult;
}

const band = (freq: number, gain: number): EqBandPayload => ({ type: 1, mode: 0, slope: 0, freq, gain, q: 1, width: 4 });

let host: HTMLDivElement;
let root: Root;

function deliver(msg: unknown) {
  act(() => {
    useToolsStore.getState().ingestServerMessage(msg as never);
    useBassJointStore.getState().ingestServerMessage(msg as never);
  });
}

function lastOf<T extends ClientMessage["type"]>(type: T): Extract<ClientMessage, { type: T }> | undefined {
  return [...sent].reverse().find((m) => m.type === type) as Extract<ClientMessage, { type: T }> | undefined;
}

/** Az összeg-mérés eredménye, ahogy a motor küldi (a nyers pontokból újraszámolva, verify_* mezőkkel). */
function sumResult(measured: number[]) {
  return {
    type: "measurement_result",
    channel: "sum",
    verify: true,
    recomputed: true,
    point_count: 2,
    points: [1, 2].map((id) => ({ id, snr_db: 40, peak_db: -10, has_ir: true })),
    freqs: FREQ,
    measured_dbs: FREQ.map(() => 0),
    bands_left: [],
    bands_right: [],
    verify_point_count: 1,
    verify_points: [{ id: 3, snr_db: 38, peak_db: -16 }],
    verify_measured_dbs: measured,
  };
}

beforeAll(() => loadI18nAndRo());

beforeEach(() => {
  sent.length = 0;
  localStorage.removeItem(BASS_JOINT_UNDO_STORAGE_KEY);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useDspStore.setState((s) => ({
    caps: ["library", "room_analysis", "room_verify", "bass_joint", "measure_sum"],
    bands: [band(1000, 1.5)],
    bandsR: [],
    eqSplit: false,
    preamp: -1,
    eqMode: 0,
    editZone: 0,
    modules: { ...s.modules, eq: true, convolver: false },
  }));
  useBassJointStore.setState({
    status: "ok",
    req: null,
    result: result(),
    error: null,
    errorPointId: null,
    undo: null,
    sum: { status: "idle", forReq: null, freqs: [], measuredDb: [], error: null },
  });
  useToolsStore.setState((prev) => ({
    room: {
      ...prev.room,
      channel: "both",
      smoothing: 3,
      result: { channel: "both", point_count: 2 } as never,
      pointCount: 2,
      points: [1, 2].map((id) => ({ id, snr_db: 40, peak_db: -10, has_ir: true })),
      analysis: {},
      measureError: null,
      sweepRunning: false,
      levelCheckRunning: false,
    },
  }));
  resetMeasure("response");
  useMeasureStore.setState({ bassJointOpen: true });
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});

afterEach(() => {
  act(() => root.unmount());
  host.remove();
});

describe("L4: az összevetés számai", () => {
  it("interpLogDb: log f-ben lineáris, a görbén kívül NaN", () => {
    expect(interpLogDb([100, 200], [0, 6], Math.sqrt(100 * 200))).toBeCloseTo(3, 9);
    expect(interpLogDb([100, 200], [0, 6], 100)).toBe(0);
    expect(Number.isNaN(interpLogDb([100, 200], [0, 6], 99))).toBe(true);
  });

  it("szintre igazít: a −6 dB és a mikrofon szintje nem számít; a szórás a pontok közti eltérésből", () => {
    const r = result();
    const c = compareSumCheck(r, r.min_phase!, FREQ, PRED.map((v) => v - 13.5))!;
    expect(c.pointId).toBe(1);
    expect(c.n).toBe(8);
    expect([c.fLo, c.fHi]).toEqual([20, 250]);
    expect(c.deviationRmsDb).toBeCloseTo(0, 9);
    expect(c.predictedResidualDb).toBeCloseTo(PRED_RMS, 9);
    expect(c.measuredResidualDb).toBeCloseTo(PRED_RMS, 9);
    expect(c.spreadDb).toBeCloseTo(0.5, 9);
    expect(c.worse).toBe(false);
  });

  it("a mért maradék > előrejelzett + 1,5 dB: figyelmeztet; a határ alatt nem", () => {
    const r = result();
    // 4 × PRED: a mért maradék 4 × 0,6495 = 2,598 dB, az előrejelzett 0,6495 dB (+1,95 dB)
    const c = compareSumCheck(r, r.min_phase!, FREQ, PRED.map((v) => 4 * v + 7))!;
    expect(c.deviationRmsDb).toBeCloseTo(3 * PRED_RMS, 9);
    expect(c.measuredResidualDb).toBeCloseTo(4 * PRED_RMS, 9);
    expect(c.worse).toBe(true);
    // 3 × PRED: +1,30 dB → nincs figyelmeztetés
    expect(compareSumCheck(r, r.min_phase!, FREQ, PRED.map((v) => 3 * v))!.worse).toBe(false);
  });

  it("kevés közös rácspontnál (szűk sáv) nincs összevetés", () => {
    const r = { ...result(), f_hi: 40 };
    expect(compareSumCheck(r, r.min_phase!, FREQ, PRED)).toBeNull();
  });
});

describe("L4: az U1 ellenőrző panel és a jelmagyarázat összeg-mérés után", () => {
  const ht = (k: string, v?: Record<string, string | number>) => translate("hu", k, v);
  const flat = FREQ.map(() => 0);
  /** A nyers „both” pontok eredményének közös mezői (külön bal / jobb EQ-hoz is). */
  const baseFields = {
    point_count: 2,
    points: [1, 2].map((id) => ({ id, snr_db: 40, peak_db: -10, has_ir: true })),
    freqs: FREQ,
    measured_dbs: flat,
    measured_left_dbs: flat,
    measured_right_dbs: flat,
    target_dbs: flat,
    bands: [],
    bands_left: [],
    bands_right: [],
    verify_round: 1,
    verify_residual_band_hz: [30, 500],
    verify_before_residual_rms_db: 2.1,
    verify_residual_rms_db: 1.2,
  };
  const sumVerify = () => ({
    ...baseFields,
    type: "measurement_result",
    channel: "sum",
    verify: true,
    recomputed: true,
    verify_point_count: 1,
    verify_points: [{ id: 3, snr_db: 38, peak_db: -16 }],
    verify_measured_dbs: flat,
    refine_stop_reason: "channel_mismatch",
  });
  const bothVerify = () => ({
    ...baseFields,
    type: "measurement_result",
    channel: "both",
    verify: true,
    recomputed: true,
    verify_point_count: 1,
    verify_points: [{ id: 4, snr_db: 38, peak_db: -10 }],
    verify_measured_dbs: flat,
    verify_measured_left_dbs: flat,
    verify_measured_right_dbs: flat,
    verify_residual_rms_left_db: 1.1,
    verify_residual_rms_right_db: 1.3,
    verify_before_residual_rms_left_db: 2.0,
    verify_before_residual_rms_right_db: 2.2,
    refine_stop_reason: "nothing_to_refine",
  });
  function renderBoth() {
    const res = useToolsStore.getState().room.result!;
    act(() =>
      root.render(
        <>
          <VerifyPanel t={ht} />
          <RoomCurveCanvas result={res} eqMode="split" />
        </>
      )
    );
  }

  beforeEach(() => localStorage.removeItem(VERIFY_SUM_STORAGE_KEY));

  it("összeg-mérés után: „a két hangfal együtt”, nincs bal / jobb / átlag felirat, a leállás saját szövege", () => {
    deliver(sumVerify());
    expect(useToolsStore.getState().room.verifySumIds).toEqual([3]);
    expect(localStorage.getItem(VERIFY_SUM_STORAGE_KEY)).toBe("[3]");
    renderBoth();
    expect(q("verify-sum")?.textContent).toBe(ht("verify.sumNote"));
    expect(q("verify-rms-l")).toBeNull();
    expect(q("verify-rms-avg")).not.toBeNull();
    expect(q("verify-stop")?.textContent).toBe(ht("verify.stop.sum"));
    expect(q("verify-proposal-block")).toBeNull();
    expect(q("room-curve-canvas-legend-verified")?.textContent).toContain(ht("verify.legendSumRound", { round: 1 }));
    expect(q("room-curve-canvas-legend-verified-l")).toBeNull();
    expect(host.textContent).not.toContain(ht("verify.legendAvgRound", { round: 1 }));
    // Az újraszámolás (verify nélkül, a nyers csatornával) a feliratot nem változtatja
    deliver({ ...sumVerify(), channel: "both", verify: undefined });
    expect(useToolsStore.getState().room.verifySumIds).toEqual([3]);
  });

  it("a következő rendes ellenőrzés után ismét a rendes felirat jön (bal / jobb), és a tároló kiürül", () => {
    deliver(sumVerify());
    deliver(bothVerify());
    expect(useToolsStore.getState().room.verifySumIds).toBeNull();
    expect(localStorage.getItem(VERIFY_SUM_STORAGE_KEY)).toBeNull();
    renderBoth();
    expect(q("verify-sum")).toBeNull();
    expect(q("verify-rms-l")).not.toBeNull();
    expect(q("verify-stop")?.textContent).toBe(ht("verify.stop.nothing_to_refine", { max: 1 }));
    expect(q("room-curve-canvas-legend-verified-l")?.textContent).toContain(ht("verify.legendLRound", { round: 1 }));
    expect(host.textContent).not.toContain(ht("verify.legendSumRound", { round: 1 }));
  });
});

describe("L4: ellenőrző összeg-mérés a panelen", () => {
  it("„measure_sum” nélkül nincs ellenőrző rész, és a tároló sem küld összeg-mérést", () => {
    useDspStore.setState({ caps: ["library", "room_analysis", "room_verify", "bass_joint"] });
    renderMeasure(root);
    act(() => void useBassJointStore.getState().apply());
    expect(q("bj-applied")?.getAttribute("data-state")).toBe("active");
    expect(q("bj-sum")).toBeNull();
    act(() => void useBassJointStore.getState().startSumCheck());
    act(() => useToolsStore.getState().startMeasurement({ sum: true }));
    expect(lastOf("start_measurement")).toBeUndefined();
  });

  it("alkalmazás előtt nincs ellenőrző rész; utána a mérés „sum” + verify, és a mért eltérést kiírja", () => {
    renderMeasure(root);
    expect(q("bj-sum")).toBeNull();
    act(() => void useBassJointStore.getState().apply());
    expect(q("bj-sum")).not.toBeNull();
    expect(q("bj-sum")?.textContent).toContain(translate("hu", "bj.sum.hint", { point: 1 }));
    click(q("bj-sum-run"));
    const sm = lastOf("start_measurement")!;
    expect(sm.channel).toBe("sum");
    expect(sm.verify).toBe(true);
    expect(sm.append).toBe(false);
    expect(sm.smoothing).toBe(6);
    expect((q("bj-sum-run") as HTMLButtonElement).disabled).toBe(true);
    expect(q("bj-sum-run")?.textContent).toBe(translate("hu", "bj.sum.running"));

    const before = sent.length;
    deliver(sumResult(PRED.map((v) => 4 * v + 7)));
    // A tárolt eredmény a nyers pontok csatornáját őrzi; a felhasználó simítása (1/3) újraszámolással visszaáll
    expect(useToolsStore.getState().room.result?.channel).toBe("both");
    const rc = sent.slice(before).find((m) => m.type === "measurement_recompute") as Record<string, unknown> | undefined;
    expect(rc?.smoothing).toBe(3);
    expect(q("bj-sum-dev")?.textContent).toBe(
      translate("hu", "bj.sum.deviation", { db: (3 * PRED_RMS).toFixed(1), lo: 20, hi: 250 })
    );
    expect(q("bj-sum-residual")?.textContent).toBe(
      translate("hu", "bj.sum.residual", { meas: (4 * PRED_RMS).toFixed(1), pred: PRED_RMS.toFixed(1) })
    );
    expect(q("bj-sum-spread")?.textContent).toBe(translate("hu", "bj.sum.spread", { db: "0.5" }));
    expect(q("bj-sum-worse")?.textContent).toBe(translate("hu", "bj.sum.worse", { diff: (3 * PRED_RMS).toFixed(1) }));
    // A „Mért eltérés…” felirat a jóváhagyott szöveg (a sávhatár nem törik: szóösszekötő és nem törő szóköz)
    const dev = translate("hu", "bj.sum.deviation", { db: "0.4", lo: 20, hi: 250 });
    expect(dev).toContain("20\u2060–\u2060250\u00a0Hz");
    expect(dev.replace(/\u2060/g, "").replace(/\u00a0/g, " ")).toBe(
      "Mért eltérés az előrejelzéstől: 0.4 dB (RMS, 20–250 Hz, szintre igazítva)"
    );
  });

  it("a nem összeg-mérés eredményét nem veszi át; hibánál a kódot írja ki; a Vissza után az ellenőrzés eltűnik", () => {
    renderMeasure(root);
    act(() => void useBassJointStore.getState().apply());
    click(q("bj-sum-run"));
    deliver({ ...sumResult(PRED), channel: "both" });
    expect(q("bj-sum-result")).toBeNull();
    expect(useBassJointStore.getState().sum.status).toBe("running");
    deliver({ type: "measurement_error", step_id: "measuring", error: "BUSY", message: "x" });
    expect(q("bj-sum-error")?.textContent).toBe(translate("hu", "bj.sum.err", { code: "BUSY" }));
    act(() => void useBassJointStore.getState().revert());
    expect(q("bj-sum")).toBeNull();
    expect(useBassJointStore.getState().sum.status).toBe("idle");
  });
});
