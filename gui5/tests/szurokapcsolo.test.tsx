/**
 * A szobakorrekció javasolt szűrőinek egyenkénti ki-be kapcsolása, a valódi komponensekkel és tárolóval. A motornak
 * küldött `apply_measurement`, a szöveges exportból visszaolvasott „Korrigált” görbe és a kiírt előerősítés
 * ugyanazzal a kiválasztással számol.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementBand, MeasurementResultMessage } from "@/ws/protocol";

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
}));

const downloads: string[] = [];
vi.mock("@/dsp/presets", async (orig) => {
  const real = await orig<typeof import("@/dsp/presets")>();
  return { ...real, triggerTextDownload: (_name: string, content: string) => downloads.push(content) };
});

import { useChartPrefs, readCursorPrefs } from "@/components/chart/chartPrefs";
import {
  activeRoomResult,
  carryRoomBandOff,
  computeRoomPreampDb,
  ROOM_BANDS_ALL_ON,
  roomSummedBoostDb,
} from "@/dsp/roomMath";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { CorrectionPanel } from "@/views/measure/CorrectionPanel";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { useT } from "@/views/measure/useMeasureModel";
import { click, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const peak = (freq: number, gainDb: number, q = 2): MeasurementBand => ({ type: 1, freq, gainDb, q });
const CUT60 = peak(60, -6);
const BOOST300 = peak(300, 3);
const CUT1K = peak(1000, -4);
const FREQS = [20, 60, 300, 1000, 5000, 20000];
const flat = FREQS.map(() => 0);

function makeResult(over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 40,
    peak_db: -6,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 40,
    point_count: 1,
    points: [{ id: 1, snr_db: 40, peak_db: -6, channel: "both", has_ir: false }],
    freqs: FREQS,
    measured_dbs: flat,
    target_dbs: flat,
    bands: [CUT60, BOOST300, CUT1K],
    ...over,
  };
}
const splitResult = () =>
  makeResult({
    measured_left_dbs: flat,
    measured_right_dbs: flat,
    bands_left: [CUT60, BOOST300],
    bands_right: [CUT1K],
  });

const room = () => useToolsStore.getState().room;
const ingest = (m: MeasurementResultMessage) => act(() => useToolsStore.getState().ingestServerMessage(m));
const lastApply = () =>
  sent.filter((m) => m.type === "apply_measurement").at(-1) as unknown as Record<string, unknown> | undefined;
const applyBtn = () => q("btn-room-apply") as HTMLButtonElement;
const sw = (key: string, i: number) => q(`room-filter-switch-${key}-${i}`);

function View() {
  return (
    <>
      <MeasureStage />
      <CorrectionPanel t={useT()} />
    </>
  );
}

/** A grafikon szöveges exportjának első „Korrigált” oszlopa (a görbe, amit a felhasználó lát). */
function correctedCurve(): number[] | null {
  downloads.length = 0;
  click(q("room-curve-canvas-export"));
  const lines = downloads[0]!.trim().split("\n");
  const header = lines.filter((l) => l.startsWith("#")).find((l) => l.includes("\t"))!.split("\t");
  const col = header.findIndex((h) => h.includes("Korrigált"));
  if (col < 0) return null;
  return lines.filter((l) => !l.startsWith("#")).map((l) => Number(l.split("\t")[col]));
}

let host: HTMLDivElement;
let root: Root;

beforeAll(loadI18nAndRo);
beforeEach(() => {
  localStorage.clear();
  vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockReturnValue(null);
  resetMeasure("response");
  useChartPrefs.setState({ hidden: {}, table: {}, zoom: {}, cursor: readCursorPrefs() });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useDspStore.setState({ bands: [], bandsR: [], eqSplit: false, preamp: 0 });
  useToolsStore.setState((s) => ({
    room: { ...s.room, result: null, eqMode: "common", headroomDb: -4, applied: false, appliedPreampDb: null, appliedBands: null, preApplySnapshot: null, refineUndo: [] },
  }));
  ingest(makeResult());
  sent.length = 0;
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
  act(() => root.render(<View />));
  click(q("btn-room-filters-toggle"));
});
afterEach(() => {
  act(() => root.unmount());
  host.remove();
  vi.restoreAllMocks();
});

describe("Javasolt szűrők kapcsolói", () => {
  it("alapból minden be van kapcsolva, és az elküldött üzenet a motor teljes listája", () => {
    expect(q("room-filters-count")!.textContent).toBe("3 / 3 bekapcsolva");
    for (const i of [0, 1, 2]) expect(sw("common", i)!.getAttribute("aria-checked")).toBe("true");
    expect(q("room-filter-common-1")!.textContent).toContain("300,0 Hz");
    expect(q("room-filter-common-1")!.textContent).toContain("+3,0 dB");
    expect(q("room-filter-common-1")!.textContent).toContain("Q 2,00");
    expect(q("btn-room-filters-all-on")!.getAttribute("aria-disabled")).toBe("true");
    click(applyBtn());
    expect(lastApply()).toEqual({
      type: "apply_measurement",
      channel: "both",
      delay_ms: 0,
      invert: false,
      preamp_db: computeRoomPreampDb(room().result, "common", -4),
      split: false,
      bands: [CUT60, BOOST300, CUT1K],
    });
  });

  it("kikapcsolt szűrő: nem kerül az üzenetbe, és a görbe, az emelés meg az előerősítés is nélküle számol", () => {
    // a harang a saját középfrekvenciáján pontosan az erősítését adja
    expect(correctedCurve()![2]).toBeCloseTo(3, 0);
    click(sw("common", 1));
    expect(sent).toEqual([]);
    expect(sw("common", 1)!.getAttribute("aria-checked")).toBe("false");
    expect(sw("common", 1)!.textContent).toBe("KI");
    expect(q("room-filters-count")!.textContent).toBe("2 / 3 bekapcsolva");

    const c = correctedCurve()!;
    expect(c[2]!).toBeLessThan(0);
    expect(c[1]!).toBeLessThan(-5.5);
    expect(q("room-filters-summary")!.textContent).toBe("Összegzett emelés: 0,0 dB · előerősítés: 0,0 dB");

    click(applyBtn());
    expect(lastApply()).toMatchObject({ bands: [CUT60, CUT1K], preamp_db: 0, split: false });
    expect(room().appliedBands!.map((b) => b.freq)).toEqual([60, 1000]);
  });

  it("„Mind be” egy kattintással visszakapcsol mindent", () => {
    click(sw("common", 0));
    click(sw("common", 2));
    click(q("btn-room-filters-all-on"));
    expect(q("room-filters-count")!.textContent).toBe("3 / 3 bekapcsolva");
    click(applyBtn());
    expect(lastApply()!.bands).toEqual([CUT60, BOOST300, CUT1K]);
  });

  it("minden kikapcsolva: a gomb tiltott, a szöveg nem ígér korrekciót, és a tároló sem küld", () => {
    for (const i of [0, 1, 2]) click(sw("common", i));
    expect(applyBtn().disabled).toBe(true);
    expect(q("room-apply-help")!.textContent).toBe("Minden javasolt szűrő ki van kapcsolva, nincs mit alkalmazni.");
    // a motor −3 dB-es ajánlása a teljes listára szólt, itt nem lehet tartalék
    expect(q("room-filters-summary")!.textContent).toContain("előerősítés: 0,0 dB");
    expect(correctedCurve()).toBeNull();
    act(() => useToolsStore.getState().applyRoomCorrection(-3));
    expect(sent).toEqual([]);
    expect(room().applied).toBe(false);
  });

  it("külön bal / jobb: csatornánként kapcsol; a kikapcsolt jobb lista üresen megy, a közös lista nem változik", () => {
    ingest(splitResult());
    act(() => useToolsStore.getState().setRoomEqMode("split"));
    click(sw("right", 0));
    expect(q("room-filters-count")!.textContent).toBe("2 / 3 bekapcsolva");
    expect(applyBtn().disabled).toBe(false);
    click(applyBtn());
    expect(lastApply()).toMatchObject({ channel: "both", split: true, bands: [CUT60, BOOST300], bands_r: [] });
    act(() => useToolsStore.getState().setRoomEqMode("common"));
    expect(q("room-filters-count")!.textContent).toBe("3 / 3 bekapcsolva");
  });
});

describe("A kiválasztás élettartama", () => {
  it("újraszámolás után a párja kikapcsolva marad, új mérésnél minden be", () => {
    click(sw("common", 1));
    // új célgörbe: más sorrend, kissé más értékek, egy új szűrő
    const recomputed = [peak(120, -2), CUT60, peak(306, 2.4), CUT1K];
    ingest(makeResult({ recomputed: true, bands: recomputed }));
    expect(room().bandOff.common).toEqual([2]);
    click(applyBtn());
    expect(lastApply()!.bands).toEqual([recomputed[0], CUT60, CUT1K]);
    ingest(makeResult());
    expect(room().bandOff).toEqual(ROOM_BANDS_ALL_ON);
  });

  it("ellenőrző mérés eredménye nem kapcsol vissza szűrőt", () => {
    click(sw("common", 1));
    ingest(makeResult({ verify: true, verify_point_count: 1, verify_points: [{ id: 9, snr_db: 40 }] as never }));
    expect(room().bandOff.common).toEqual([1]);
  });

  it("mentett mérés betöltésekor minden be", () => {
    click(sw("common", 0));
    act(() => useToolsStore.getState().loadSavedMeasurement(makeResult(), "common"));
    expect(q("room-filters-count")!.textContent).toBe("3 / 3 bekapcsolva");
  });

  it("carryRoomBandOff: más előjel, távoli frekvencia vagy közelebbi másik szűrő nem pár", () => {
    const prev = makeResult({ bands: [peak(100, -3), peak(104, -5)] });
    const off = { ...ROOM_BANDS_ALL_ON, common: [0] };
    const carry = (bands: MeasurementBand[]) => carryRoomBandOff(prev, makeResult({ bands }), off).common;
    expect(carry([peak(100, 3)])).toEqual([]);
    expect(carry([peak(120, -3)])).toEqual([]);
    expect(carry([peak(103.5, -5)])).toEqual([]);
    expect(carry([peak(104, -5), peak(100.5, -2.5)])).toEqual([1]);
  });
});

describe("activeRoomResult és összegzett emelés", () => {
  it("kikapcsolás nélkül ugyanaz az objektum", () => {
    const r = makeResult();
    expect(activeRoomResult(r, ROOM_BANDS_ALL_ON)).toBe(r);
  });

  it("két átfedő emelés közül az egyik kikapcsolása csökkenti a csúcsot és az előerősítést", () => {
    const r = makeResult({ bands: [peak(100, 3), peak(100, 2)] });
    expect(roomSummedBoostDb(r, "common")).toBeCloseTo(5, 1);
    expect(computeRoomPreampDb(r, "common", -4)).toBeCloseTo(-9, 1);
    const one = activeRoomResult(r, { ...ROOM_BANDS_ALL_ON, common: [1] });
    expect(roomSummedBoostDb(one, "common")).toBeCloseTo(3, 1);
    expect(computeRoomPreampDb(one, "common", -4)).toBeCloseTo(-7, 1);
  });
});
