/**
 * U3a: az ellenőrző mérés és a finomító kör a gui5 tárolójában (valódi `useToolsStore`, elkapott `sendEngineMessage`).
 * A fixtúra a motor `measurement_result` alakja (`measurement_session.hpp`, appendVerify / appendRefine) az U2 élő
 * próbájának számaival (102,7 Hz −3,00 dB Q 1,5; 1. kör → javasolt 2. kör).
 */
import { beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, EqBandPayload, MeasurementResultMessage, RefineBand } from "@/ws/protocol";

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

import { useDspStore } from "@/store/dspStore";
import {
  ROOM_VERIFY_CAP,
  VERIFY_UNSUPPORTED,
  roomUndoTarget,
  useToolsStore,
} from "@/store/toolsStore";

const INITIAL = {
  dsp: useDspStore.getState(),
  tools: useToolsStore.getState(),
};

/** A finomító kör sávjai: a kézi polc (mód 3, x2, szélesség 2) változatlanul tér vissza. */
const REFINE_BANDS: RefineBand[] = [
  { type: 1, freq: 102.7, gainDb: -3.0, q: 1.5, mode: 0, slope: 0, width: 4 },
  { type: 1, freq: 1000, gainDb: 3.0, q: 1.0, mode: 0, slope: 0, width: 4 },
  { type: 3, freq: 8000, gainDb: -2.0, q: 0.7, mode: 3, slope: 1, width: 2 },
];
const REFINE_L: RefineBand[] = [
  { type: 1, freq: 98.0, gainDb: -2.5, q: 1.4, mode: 0, slope: 0, width: 4 },
  { type: 3, freq: 8000, gainDb: -2.0, q: 0.7, mode: 3, slope: 1, width: 2 },
];
const REFINE_R: RefineBand[] = [{ type: 1, freq: 120.0, gainDb: -4.0, q: 2.0, mode: 2, slope: 0, width: 6 }];

const FREQS = [20, 50, 100, 200, 500, 1000, 5000, 20000];

function rawResult(over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 42,
    peak_db: -12,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 40,
    point_count: 1,
    points: [{ id: 1, snr_db: 42, peak_db: -12, has_ir: true }],
    freqs: FREQS,
    measured_dbs: FREQS.map(() => 0),
    target_dbs: FREQS.map(() => 0),
    bands: [{ type: 1, freq: 100, gainDb: -6, q: 1 }],
    // A nyers mérés késleltetése és polaritása: a finomítás NEM ezeket küldi (G6)
    delay_ms: 0,
    inverted: false,
    ...over,
  };
}

/** Friss ellenőrző eredmény (U1: `recomputed: true` + `verify: true`) javasolt 2. körrel. */
function verifyResult(over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  return rawResult({
    recomputed: true,
    verify: true,
    verify_point_count: 1,
    verify_points: [{ id: 2, snr_db: 38.5, peak_db: -14 }],
    verify_measured_dbs: FREQS.map(() => 0.5),
    verify_residual_rms_db: 3.31,
    verify_before_residual_rms_db: 5.2,
    verify_residual_band_hz: [30, 500],
    verify_snr_db: 38.5,
    verify_snr_drop_db: 3.5,
    verify_preamp_db: 0,
    verify_low_snr: false,
    verify_round: 1,
    refine_rms_db: 3.31,
    refine_damping: 0.6,
    refine_max_rounds: 3,
    refine_round: 2,
    refine_bands: REFINE_BANDS,
    // A motor tartalék nélküli előerősítése: −(csúcs) = −3 dB
    refine_preamp_db: -3.0,
    refine_predicted_rms_db: 1.51,
    ...over,
  });
}

function payload(b: Partial<EqBandPayload>): EqBandPayload {
  return { type: 1, mode: 0, slope: 0, freq: 100, gain: 0, q: 1, width: 4, ...b };
}

function ingest(m: MeasurementResultMessage): void {
  useToolsStore.getState().ingestServerMessage(m as never);
}

function applies(): Extract<ClientMessage, { type: "apply_measurement" }>[] {
  return sent.filter((m): m is Extract<ClientMessage, { type: "apply_measurement" }> => m.type === "apply_measurement");
}

beforeEach(() => {
  sent.length = 0;
  useDspStore.setState(INITIAL.dsp, true);
  useToolsStore.setState(INITIAL.tools, true);
  useDspStore.setState((s) => ({
    caps: ["room_analysis", "room_phase", ROOM_VERIFY_CAP],
    eqSplit: false,
    bands: [payload({ freq: 100, gain: -6 })],
    bandsR: [],
    preamp: 0,
    modules: { ...s.modules, eq: true, limiter: false },
    // A felhasználó azóta beállított késleltetése és polaritása (a mérésé 0 / ki)
    outstage: { ...s.outstage, delayL: 3.5, delayR: 3.5, invertL: true, invertR: true },
  }));
  useToolsStore.setState((s) => ({ room: { ...s.room, headroomDb: -4, eqMode: "common" } }));
});

describe("U3a: ellenőrző mérés indítása", () => {
  it("room_verify cap nélkül nem küld semmit, és VERIFY_UNSUPPORTED hibát ad (G8)", () => {
    useDspStore.setState({ caps: ["room_analysis", "room_phase"] });
    useToolsStore.getState().startMeasurement({ verify: true });
    expect(sent.filter((m) => m.type === "start_measurement")).toHaveLength(0);
    expect(useToolsStore.getState().room.measureError).toBe(VERIFY_UNSUPPORTED);
    expect(useToolsStore.getState().room.sweepRunning).toBe(false);
  });

  it("a cappel verify: true-t küld, a csatorna és a hozzáfűzés a tárolóé", () => {
    useToolsStore.setState((s) => ({ room: { ...s.room, channel: "left", appendNextPoint: false } }));
    useToolsStore.getState().startMeasurement({ verify: true });
    const m = sent.find((x) => x.type === "start_measurement") as Record<string, unknown> | undefined;
    expect(m).toBeDefined();
    expect(m!.verify).toBe(true);
    expect(m!.channel).toBe("left");
    expect(m!.append).toBe(false);
    const r = useToolsStore.getState().room;
    expect(r.verifyRunning).toBe(true);
    expect(r.verifyChannel).toBe("left");
  });

  it("G2: ellenőrzésnél a nyers pontok elemzései megmaradnak (új nyers mérésnél nem)", () => {
    const entry = { req: "r1", status: "done", result: null, error: null } as never;
    ingest(rawResult());
    useToolsStore.setState((s) => ({ room: { ...s.room, analysis: { "1:mono:acoustics": entry } } }));

    useToolsStore.getState().startMeasurement({ verify: true });
    expect(Object.keys(useToolsStore.getState().room.analysis)).toEqual(["1:mono:acoustics"]);
    ingest(verifyResult());
    expect(Object.keys(useToolsStore.getState().room.analysis)).toEqual(["1:mono:acoustics"]);

    // Ellenpróba: új, nem hozzáfűzött nyers mérés eldobja
    useToolsStore.getState().startMeasurement();
    expect(useToolsStore.getState().room.analysis).toEqual({});
  });

  it("a nyers mérés mikrofonját megjegyzi, az ellenőrző mérés nem írja felül", () => {
    useToolsStore.setState((s) => ({ room: { ...s.room, selectedMicId: "mic-a" } }));
    useToolsStore.getState().startMeasurement();
    expect(useToolsStore.getState().room.rawMeasureMic?.micId).toBe("mic-a");
    useToolsStore.setState((s) => ({ room: { ...s.room, selectedMicId: "mic-b", sweepRunning: false } }));
    useToolsStore.getState().startMeasurement({ verify: true });
    expect(useToolsStore.getState().room.rawMeasureMic?.micId).toBe("mic-a");
  });
});

describe("U3a: az ellenőrző eredmény", () => {
  it("G3: a verifyDone az ellenőrző pontra áll be, a folyamatjelző a végére ér", () => {
    ingest(rawResult());
    useToolsStore.getState().startMeasurement({ verify: true });
    ingest(verifyResult());
    const r = useToolsStore.getState().room;
    expect(r.verifyDone).toEqual({ pointId: 2, no: 1, snr: 38.5 });
    expect(r.sweepProgress).toBe(1);
    expect(r.verifyRunning).toBe(false);
    expect(r.result?.refine_round).toBe(2);
    // A nyers pontok listája változatlan (a motor újraszámolta)
    expect(r.points.map((p) => p.id)).toEqual([1]);
  });

  it("ellenőrző pont nélküli újraszámolás törli a verifyDone-t", () => {
    ingest(rawResult());
    useToolsStore.getState().startMeasurement({ verify: true });
    ingest(verifyResult());
    ingest(rawResult({ recomputed: true }));
    expect(useToolsStore.getState().room.verifyDone).toBeNull();
  });
});

describe("U3a: a finomítás alkalmazása", () => {
  function setupVerify(over: Partial<MeasurementResultMessage> = {}, channel: "both" | "left" | "right" = "both") {
    useToolsStore.setState((s) => ({ room: { ...s.room, channel } }));
    ingest(rawResult({ channel }));
    useToolsStore.getState().startMeasurement({ verify: true });
    ingest(verifyResult({ channel, ...over }));
    sent.length = 0;
  }

  it("a refine_bands-et változatlanul küldi (mode, slope, width is)", () => {
    setupVerify();
    expect(useToolsStore.getState().applyRoomRefine()).toBe(true);
    const a = applies();
    expect(a).toHaveLength(1);
    expect(a[0]!.channel).toBe("both");
    expect(a[0]!.split).toBe(false);
    expect(a[0]!.bands).toEqual(REFINE_BANDS);
    expect(a[0]!.bands_r).toBeUndefined();
  });

  it("D3 (G7): az előerősítés a motoré és a „Tartalék” képlet kisebbike (−(3 + 4) dB, nem −3 dB)", () => {
    setupVerify();
    useToolsStore.getState().applyRoomRefine();
    const pre = applies()[0]!.preamp_db;
    expect(pre).toBeLessThan(-3.0);
    expect(pre).toBeGreaterThanOrEqual(-7.2);
    expect(pre).toBeLessThanOrEqual(-6.8);
    expect(useToolsStore.getState().room.appliedPreampDb).toBe(pre);
  });

  it("D3: ha a motor értéke a kisebb, azt küldi", () => {
    setupVerify({ refine_preamp_db: -9.5 });
    useToolsStore.getState().applyRoomRefine();
    expect(applies()[0]!.preamp_db).toBe(-9.5);
  });

  it("G6: a késleltetés és a polaritás a felhasználó mostani értéke, nem a mérésé", () => {
    setupVerify();
    useToolsStore.getState().applyRoomRefine();
    const a = applies()[0]!;
    expect(a.delay_ms).toBe(3.5);
    expect(a.invert).toBe(true);
  });

  it("G6: eltérő bal / jobb késleltetésnél az alkalmazás után visszaírja a felhasználóét", () => {
    useDspStore.setState((s) => ({ outstage: { ...s.outstage, delayL: 1.25, delayR: 2.0, invertL: false, invertR: true } }));
    setupVerify();
    useToolsStore.getState().applyRoomRefine();
    const iApply = sent.findIndex((m) => m.type === "apply_measurement");
    const iOut = sent.findIndex((m) => m.type === "set_outstage");
    expect(iApply).toBeGreaterThanOrEqual(0);
    expect(iOut).toBeGreaterThan(iApply);
    const o = sent[iOut] as Record<string, unknown>;
    expect([o.delayL, o.delayR, o.invertL, o.invertR]).toEqual([1.25, 2.0, 0, 1]);
  });

  it("negatív előerősítésnél a limiter magától bekapcsol (az alkalmazás előtt)", () => {
    setupVerify();
    useToolsStore.getState().applyRoomRefine();
    const iLim = sent.findIndex((m) => JSON.stringify(m).includes("limiter"));
    const iApply = sent.findIndex((m) => m.type === "apply_measurement");
    expect(iLim).toBeGreaterThanOrEqual(0);
    expect(iLim).toBeLessThan(iApply);
    expect(useDspStore.getState().modules.limiter).toBe(true);
  });

  it("külön bal / jobb lánc „both” pontokkal: csatornánként, split: true", () => {
    useDspStore.setState({ eqSplit: true, bandsR: [payload({ freq: 110, gain: -5 })] });
    setupVerify({ refine_bands: undefined, refine_bands_left: REFINE_L, refine_bands_right: REFINE_R });
    expect(useToolsStore.getState().applyRoomRefine()).toBe(true);
    const a = applies()[0]!;
    expect(a.channel).toBe("both");
    expect(a.split).toBe(true);
    expect(a.bands).toEqual(REFINE_L);
    expect(a.bands_r).toEqual(REFINE_R);
  });

  it("közös lánc „both” pontokkal: az EQ-mód dönt (közös → átlaglista, split → bal / jobb lista)", () => {
    setupVerify({ refine_bands_left: REFINE_L, refine_bands_right: REFINE_R });
    useToolsStore.getState().applyRoomRefine();
    expect(applies()[0]!.split).toBe(false);
    expect(applies()[0]!.bands).toEqual(REFINE_BANDS);

    setupVerify({ refine_bands_left: REFINE_L, refine_bands_right: REFINE_R });
    // Az EQ-mód a felhasználó választása az eredmény után (a tároló „both” sávok nélküli eredménynél közösre áll)
    useToolsStore.setState((s) => ({ room: { ...s.room, eqMode: "split", refineAppliedRound: null } }));
    useToolsStore.getState().applyRoomRefine();
    expect(applies()[0]!.split).toBe(true);
    expect(applies()[0]!.bands).toEqual(REFINE_L);
    expect(applies()[0]!.bands_r).toEqual(REFINE_R);
  });

  it("egy csatornás ellenőrzés külön bal / jobb láncon: csak a mért csatornára, annak késleltetésével", () => {
    useDspStore.setState((s) => ({
      eqSplit: true,
      bandsR: [payload({ freq: 110, gain: -5 })],
      outstage: { ...s.outstage, delayL: 0.5, delayR: 4.0, invertL: false, invertR: true },
    }));
    setupVerify({}, "right");
    expect(useToolsStore.getState().applyRoomRefine()).toBe(true);
    const a = applies()[0]!;
    expect(a.channel).toBe("right");
    expect(a.split).toBeUndefined();
    expect(a.delay_ms).toBe(4.0);
    expect(a.invert).toBe(true);
    expect(sent.some((m) => m.type === "set_outstage")).toBe(false);
  });

  it("külön bal / jobb láncon ismeretlen csatornájú átlaglistát nem alkalmaz (a másik csatornát felülírná)", () => {
    useDspStore.setState({ eqSplit: true });
    setupVerify();
    useToolsStore.setState((s) => ({ room: { ...s.room, verifyChannel: null } }));
    expect(useToolsStore.getState().applyRoomRefine()).toBe(false);
    expect(applies()).toHaveLength(0);
  });

  it("leállásnál, fájlból betöltött mérésnél és másodszorra nem küld", () => {
    setupVerify({ refine_round: undefined, refine_bands: undefined, refine_stop_reason: "max_rounds" });
    expect(useToolsStore.getState().applyRoomRefine()).toBe(false);

    setupVerify();
    useToolsStore.setState((s) => ({ room: { ...s.room, loadedFromFile: true } }));
    expect(useToolsStore.getState().applyRoomRefine()).toBe(false);

    setupVerify();
    expect(useToolsStore.getState().applyRoomRefine()).toBe(true);
    expect(useToolsStore.getState().applyRoomRefine()).toBe(false);
    expect(applies()).toHaveLength(1);
  });
});

describe("U3a (D4): körönkénti visszavonás", () => {
  it("előbb a finomító kör előtti láncra, utána a korrekció előtti állapotra lép vissza", () => {
    // Alapkorrekció (1. kör): a felhasználó előtte üres EQ-val, 0 dB-lel
    useDspStore.setState({ bands: [], preamp: 0 });
    ingest(rawResult());
    useToolsStore.getState().applyRoomCorrection(-6);
    // A motor visszaküldi az új láncot; itt a store-ba írjuk (1. kör)
    const round1 = [payload({ freq: 100, gain: -6 })];
    useDspStore.setState({ bands: round1, preamp: -6 });

    useToolsStore.getState().startMeasurement({ verify: true });
    ingest(verifyResult());
    expect(useToolsStore.getState().applyRoomRefine()).toBe(true);
    expect(roomUndoTarget(useToolsStore.getState().room)).toEqual({ kind: "round", round: 1 });

    sent.length = 0;
    useToolsStore.getState().undoRoomCorrection();
    const eq1 = sent.find((m) => m.type === "set_eq") as Record<string, unknown>;
    expect(eq1.bands).toEqual(round1);
    expect(eq1.preamp).toBe(-6);
    const r1 = useToolsStore.getState().room;
    expect(r1.refineUndo).toHaveLength(0);
    expect(r1.applied).toBe(true);
    expect(r1.refineAppliedRound).toBeNull();
    expect(roomUndoTarget(r1)).toEqual({ kind: "before" });

    sent.length = 0;
    useToolsStore.getState().undoRoomCorrection();
    const eq0 = sent.find((m) => m.type === "set_eq") as Record<string, unknown>;
    expect(eq0.bands).toEqual([]);
    expect(eq0.preamp).toBe(0);
    expect(useToolsStore.getState().room.applied).toBe(false);
    expect(roomUndoTarget(useToolsStore.getState().room)).toBeNull();
  });

  it("a visszavont kör javaslata újra alkalmazható", () => {
    ingest(rawResult());
    useToolsStore.getState().startMeasurement({ verify: true });
    ingest(verifyResult());
    expect(useToolsStore.getState().applyRoomRefine()).toBe(true);
    useToolsStore.getState().undoRoomCorrection();
    expect(useToolsStore.getState().applyRoomRefine()).toBe(true);
  });
});
