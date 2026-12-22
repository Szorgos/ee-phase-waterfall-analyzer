import { beforeEach, expect, it, vi } from "vitest";
vi.mock("@/ws/session", () => ({ sendEngineMessage: () => true, sendEngineBinary: () => true, changeLanguageAndSync: () => {}, changeTargetAndReconnect: () => {} }));
import { useToolsStore } from "@/store/toolsStore";
import { ROOM_BANDS_ALL_ON } from "@/dsp/roomMath";
const F = [20, 60, 300, 1000, 5000, 20000], flat = F.map(() => 0);
const pk = (freq: number, gainDb: number) => ({ type: 1, freq, gainDb, q: 2 });
const res = (id: number, at: number, bands: any[], over: any = {}): any => ({ type: "measurement_result", channel: "both", snr_db: 40 + id, peak_db: -6, recommended_preamp_db: -3, speaker_low_cutoff_hz: 40, point_count: 1,
  points: [{ id, snr_db: 40 + id, peak_db: -6, channel: "both", has_ir: true, measured_at: at }], freqs: F, measured_dbs: flat, target_dbs: flat, bands, ...over });
const A = [pk(60, -6), pk(300, 3), pk(1000, -4)], B = [pk(61, -9), pk(310, 2), pk(2000, -4)];
const S = () => useToolsStore.getState(), off = () => S().room.bandOff.common;
const be = (m: any) => S().ingestServerMessage(m);
beforeEach(() => { localStorage.clear(); useToolsStore.setState((s) => ({ room: { ...s.room, result: null, points: [], loadedFromFile: false, bandOff: ROOM_BANDS_ALL_ON, appliedBandOff: ROOM_BANDS_ALL_ON } })); be(res(1, 1000, A)); S().toggleRoomBand("common", 0); expect(off()).toEqual([0]); });
it("1 új mérés: minden be", () => { be(res(2, 2000, B)); expect(off()).toEqual([]); });
it("2 ugyanaz a mérés visszatöltve: a kikapcsolás marad", () => { be(res(1, 1000, A, { recomputed: true, restored: true })); expect(off()).toEqual([0]); });
it("3 összes törlése, majd visszatöltött másik mérés: minden be", () => { S().clearMeasurementPoints(); be(res(2, 2000, B, { recomputed: true, restored: true })); expect(off()).toEqual([]); });
it("4 csatlakozáskor MÁSIK mérés jön (recomputed): minden be?", () => { S().syncMeasurementPoints(); be(res(2, 2000, B, { recomputed: true, restored: true })); expect(off()).toEqual([]); });
it("5 fájlból betöltött mérés szűrője ki, majd a motor mérése jön: a fájlé nem kerül át, a motor mérésének megőrzött kiválasztása él", () => { S().loadSavedMeasurement(res(7, 500, B)); expect(off()).toEqual([]); S().toggleRoomBand("common", 1); S().syncMeasurementPoints(); be(res(1, 1000, A, { recomputed: true })); expect(off()).toEqual([0]); });
it("6 korábbi mérés visszatöltve, azon kikapcsolás, majd új mérés: minden be", () => { be(res(1, 1000, A, { recomputed: true, restored: true })); be(res(3, 3000, B)); expect(off()).toEqual([]); expect(S().room.appliedBandOff.common).toEqual([]); });it("7 pont törlése után (a pontok részhalmaza) a kikapcsolás marad", () => {
  const two = (o: any) => { const r = res(1, 1000, A, o); r.points.push({ ...r.points[0], id: 2, snr_db: 42 }); r.point_count = 2; return r; };
  be(two({})); S().toggleRoomBand("common", 0); be(res(1, 1000, A, { recomputed: true })); expect(off()).toEqual([0]); });
it("8 régi motor (idő nélkül): az újraszámolás megtartja", () => { const r = (o: any) => { const m = res(1, 0, A, o); delete m.points[0].measured_at; return m; }; be(r({})); S().toggleRoomBand("common", 0); be(r({ recomputed: true })); expect(off()).toEqual([0]); });
it("9 az összes pont törlése a kiválasztást is alaphelyzetbe teszi", () => { S().clearMeasurementPoints(); expect(S().room.result).toBeNull(); expect(S().room.bandOff).toEqual(ROOM_BANDS_ALL_ON); expect(S().room.appliedBandOff).toEqual(ROOM_BANDS_ALL_ON); });
