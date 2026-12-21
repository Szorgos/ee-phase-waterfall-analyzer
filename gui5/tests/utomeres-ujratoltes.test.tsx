/**
 * Utómérés, újratöltés: az alkalmazott szobakorrekció felületi állapota a lap újratöltése után (valódi `toolsStore`,
 * `dspStore`, `roomAppliedPersist`, `MeasureInspector`; elkapott `sendEngineMessage`; a motor `state` üzenetei a
 * `dspStore.ingestServerMessage`-en át). Az „újratöltés” itt: a tárolók alapállapotba, a modul új lapbetöltésre, a
 * `localStorage` marad. Ellenőrzi:
 *  - a finomító kör alkalmazása után a tároló a kört, a visszavonási pontot és a motor láncának ujjlenyomatát őrzi;
 *  - újratöltés után ugyanazzal a lánccal a kör és a visszavonás visszaáll, és a visszavonás a kör előtti láncot küldi;
 *  - ha a motor lánca közben más lett, nincs visszaállítás, a tároló törlődik, és a felirat nem mondja, hogy nincs
 *    korrekció („a motorban EQ él”, a kör nem ismert), a visszavonás pedig nem kínál olyat, amit nem tud;
 *  - tároló nélkül (másik eszköz) a javaslat, ha már a motor láncában van, nem kínálódik fel újra;
 *  - kikapcsolt EQ-nál a régi „nincs alkalmazva” marad.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, EqBandPayload, MeasurementResultMessage, RefineBand, ServerMessage } from "@/ws/protocol";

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

import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import {
  restoreRoomAppliedIfChainMatches,
  resetRoomAppliedPersistForTests,
  ROOM_APPLIED_STORAGE_KEY,
  startRoomAppliedPersistence,
} from "@/store/roomAppliedPersist";
import { useSystemStore } from "@/store/systemStore";
import { ROOM_VERIFY_CAP, useToolsStore } from "@/store/toolsStore";
import { MeasureInspector } from "@/views/measure/MeasureInspector";
import { clickAsync, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const tt = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);

const FREQS = Array.from({ length: 136 }, (_, i) => 20 * 2 ** (i / 24));
const CUR: EqBandPayload[] = [
  { type: 1, mode: 0, slope: 0, freq: 63, gain: -5, q: 4.4, width: 4 },
  { type: 1, mode: 0, slope: 0, freq: 1000, gain: 3, q: 1, width: 4 },
];
const REFINE: RefineBand[] = [
  { type: 1, freq: 63, gainDb: -2, q: 4.4, mode: 0, slope: 0, width: 4 },
  { type: 1, freq: 1000, gainDb: 3, q: 1, mode: 0, slope: 0, width: 4 },
  { type: 1, freq: 160, gainDb: -3, q: 2, mode: 0, slope: 0, width: 4 },
];
const asPayload = (bs: readonly RefineBand[]): EqBandPayload[] =>
  bs.map((b) => ({ type: b.type, mode: b.mode ?? 0, slope: b.slope ?? 0, freq: b.freq, gain: b.gainDb, q: b.q, width: b.width ?? 4 }));

function verifyResult(): MeasurementResultMessage {
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 42,
    peak_db: -12,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 40,
    point_count: 3,
    points: [1, 2, 3].map((id) => ({ id, snr_db: 42, peak_db: -12, has_ir: true })),
    freqs: FREQS,
    measured_dbs: FREQS.map(() => 1),
    target_dbs: FREQS.map(() => 0),
    bands: [{ type: 1, freq: 63, gainDb: -5, q: 4.4 }],
    delay_ms: 0,
    inverted: false,
    recomputed: true,
    verify: true,
    verify_point_count: 3,
    verify_points: [{ id: 7, snr_db: 38.5, peak_db: -14 }],
    verify_measured_dbs: FREQS.map(() => 0.5),
    verify_residual_rms_db: 0.9,
    verify_before_residual_rms_db: 1.7,
    verify_residual_band_hz: [30, 500],
    verify_round: 1,
    refine_rms_db: 0.9,
    refine_damping: 0.6,
    refine_max_rounds: 3,
    refine_round: 2,
    refine_bands: REFINE,
    refine_preamp_db: -4,
    refine_predicted_rms_db: 0.5,
  } as MeasurementResultMessage;
}

/** A motor teljes állapota (a fő lánc) – ugyanaz az út, amin a valódi `state` jön. */
function engineState(bands: EqBandPayload[], preamp: number, eq = true) {
  const msg = { type: "state", caps: ["library", "room_analysis", ROOM_VERIFY_CAP], bands, bandsR: [], eqSplit: false, preamp, modules: { eq, limiter: true } };
  act(() => {
    useDspStore.getState().ingestServerMessage(msg as unknown as ServerMessage);
    useToolsStore.getState().ingestServerMessage(msg as unknown as ServerMessage);
  });
}

/** A felület a motortól kapott eredményt mutatja (élő mérés, nem fájl). */
function engineResult() {
  useToolsStore.setState((prev) => ({
    room: {
      ...prev.room,
      step: 3,
      channel: "both",
      result: verifyResult(),
      resultAt: Date.now(),
      pointCount: 3,
      points: verifyResult().points ?? [],
      loadedFromFile: false,
      smoothing: 6,
      verifyChannel: "both",
      eqMode: "common",
      sweepRunning: false,
    },
  }));
}

const INITIAL = { dsp: useDspStore.getState(), tools: useToolsStore.getState() };
let stopPersist: (() => void) | null = null;

/** Új lapbetöltés: a tárolók alapállapotban, a modul újra, a `localStorage` marad. */
function freshPage() {
  stopPersist?.();
  useDspStore.setState(INITIAL.dsp, true);
  useToolsStore.setState(INITIAL.tools, true);
  resetRoomAppliedPersistForTests();
  stopPersist = startRoomAppliedPersistence();
}

beforeAll(loadI18nAndRo);

let container: HTMLDivElement;
let root: Root;

beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  freshPage();
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useSystemStore.setState({ activeModal: null });
  resetMeasure("response");
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
  stopPersist?.();
  stopPersist = null;
});

const render = () => act(() => root.render(<MeasureInspector />));
const text = (id: string) => q(id)?.textContent ?? null;
const saved = () => {
  const raw = localStorage.getItem(ROOM_APPLIED_STORAGE_KEY);
  return raw ? (JSON.parse(raw) as { refineAppliedRound: number | null; refineUndo: unknown[]; chain: string }) : null;
};

/** Első lapbetöltés: a motor a kör előtti láncot tartja, a felület alkalmazza a 2. kört, a motor visszaküldi. */
function applyRound2(): number {
  engineState(CUR, -4);
  expect(restoreRoomAppliedIfChainMatches()).toBe(false);
  engineResult();
  act(() => {
    expect(useToolsStore.getState().applyRoomRefine()).toBe(true);
  });
  const apply = sent.find((m) => m.type === "apply_measurement") as { preamp_db: number } | undefined;
  expect(apply).toBeDefined();
  engineState(asPayload(REFINE), apply!.preamp_db);
  return apply!.preamp_db;
}

describe("Utómérés, újratöltés: az alkalmazott állapot megmarad", () => {
  it("alkalmazás után a tároló a kört, a visszavonási pontot és a motor láncát őrzi", () => {
    applyRound2();
    const s = saved();
    expect(s?.refineAppliedRound).toBe(2);
    expect(s?.refineUndo).toHaveLength(1);
    expect(s?.chain).toContain("160.00");
  });

  it("újratöltés után ugyanazzal a lánccal a kör és a visszavonás visszaáll; a visszavonás a kör előtti láncot küldi", async () => {
    const preamp = applyRound2();
    freshPage();
    engineState(asPayload(REFINE), preamp);
    expect(restoreRoomAppliedIfChainMatches()).toBe(true);
    engineResult();
    render();
    expect(text("meas-sec-eq-toggle")).toBe(tt("meas.eqTitle") + tt("meas.eqApplied"));
    expect(q("verify-applied")).not.toBeNull();
    expect(q("btn-verify-apply")).toBeNull();
    expect(text("btn-room-undo")).toContain(tt("verify.undoToRound", { round: 1 }));
    sent.length = 0;
    await clickAsync(q("btn-room-undo")!);
    const eq = sent.find((m) => m.type === "set_eq") as { bands: EqBandPayload[]; preamp: number } | undefined;
    expect(eq?.bands.map((b) => [b.freq, b.gain])).toEqual([
      [63, -5],
      [1000, 3],
    ]);
    expect(eq?.preamp).toBe(-4);
  });

  it("ha a motor lánca közben más lett: nincs visszaállítás, a tároló törlődik, a felirat nem mondja, hogy nincs korrekció", () => {
    const preamp = applyRound2();
    freshPage();
    const changed = asPayload(REFINE).map((b, i) => (i === 0 ? { ...b, gain: b.gain - 1 } : b));
    engineState(changed, preamp);
    expect(restoreRoomAppliedIfChainMatches()).toBe(false);
    expect(saved()).toBeNull();
    engineResult();
    render();
    expect(useToolsStore.getState().room.applied).toBe(false);
    expect(text("meas-sec-eq-toggle")).toBe(tt("meas.eqTitle") + tt("meas.eqEngineActive"));
    expect(text("room-verify-not-applied")).toBe(tt("verify.engineEqUnknown"));
    expect((q("btn-room-undo") as HTMLButtonElement).disabled).toBe(true);
  });

  it("tároló nélkül (másik eszköz): ha a javaslat már a motor láncában van, nem kínálja fel újra", () => {
    const preamp = applyRound2();
    localStorage.clear();
    freshPage();
    engineState(asPayload(REFINE), preamp);
    expect(restoreRoomAppliedIfChainMatches()).toBe(false);
    engineResult();
    render();
    expect(q("verify-in-chain")?.querySelector("span")?.textContent).toBe(tt("verify.inChainAlready", { round: 2 }));
    expect(q("btn-verify-apply")).toBeNull();
  });

  it("kikapcsolt EQ-nál a felirat továbbra is „nincs alkalmazva”", () => {
    engineState(CUR, -4, false);
    restoreRoomAppliedIfChainMatches();
    engineResult();
    render();
    expect(text("meas-sec-eq-toggle")).toBe(tt("meas.eqTitle") + tt("meas.eqNotApplied"));
  });
});
