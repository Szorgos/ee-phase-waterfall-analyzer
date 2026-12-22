/**
 * A szobakorrekció kikapcsolt szűrőinek megőrzése: a program újraindítása (üres tároló, a motor visszatöltött mérése),
 * törlés, több ablak, és a kézzel mentett mérésfájl. A motor üzenetei a valódi feldolgozón mennek át, a mentés és a
 * betöltés a valódi gombokon.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementBand, MeasurementResultMessage, ServerMessage } from "@/ws/protocol";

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
vi.mock("@/dsp/presets", async (orig) => ({
  ...(await orig<Record<string, unknown>>()),
  triggerTextDownload: (_n: string, text: string) => downloads.push(text),
}));

import { RoomCorrectionDialog } from "@/components/dialogs/RoomCorrectionDialog";
import { carryRoomBandOff, ROOM_BANDS_ALL_ON } from "@/dsp/roomMath";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { ROOM_FILTERS_STORAGE_KEY as KEY } from "@/store/roomFiltersPersist";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { CorrectionPanel } from "@/views/measure/CorrectionPanel";
import { useT } from "@/views/measure/useMeasureModel";
import { click, clickAsync, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const peak = (freq: number, gainDb: number, q = 2): MeasurementBand => ({ type: 1, freq, gainDb, q });
const CUT60 = peak(60, -6);
const BOOST300 = peak(300, 3);
const CUT1K = peak(1000, -4);
const T0 = 1_766_000_000;

type P = MeasurementResultMessage["points"][number];
const point = (id: number, over: Partial<P> = {}): P => ({
  id,
  snr_db: 40,
  peak_db: -6,
  channel: "both",
  has_ir: false,
  measured_at: T0 + id,
  ...over,
});

/** A motor mostani mérése, ahogy csatlakozáskor vagy újraszámoláskor küldi. */
function result(over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  const freqs = [20, 60, 300, 1000, 5000, 20000];
  const flat = freqs.map(() => 0);
  const points = over.points ?? [point(1)];
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 40,
    peak_db: -6,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 40,
    point_count: points.length,
    points,
    freqs,
    measured_dbs: flat,
    target_dbs: flat,
    bands: [CUT60, BOOST300, CUT1K],
    recomputed: true,
    ...over,
  };
}

const store = () => useToolsStore.getState();
const room = () => store().room;
const ingest = (m: unknown) => act(() => store().ingestServerMessage(m as ServerMessage));
const toggle = (i: number, list: "common" | "left" | "right" = "common") => act(() => store().toggleRoomBand(list, i));
const cleared = () => ingest({ type: "measurement_points_updated", point_count: 0, points: [] });
const INITIAL = { dsp: useDspStore.getState(), tools: useToolsStore.getState() };
/** A felület újraindítása: a tárolók üresek, a `localStorage` marad. */
const restart = () =>
  act(() => {
    useDspStore.setState(INITIAL.dsp, true);
    useToolsStore.setState(INITIAL.tools, true);
  });

let container: HTMLDivElement;
let host: Root;
const show = (node: React.ReactNode) => act(() => host.render(node));
function Panel() {
  return <CorrectionPanel t={useT()} />;
}

beforeAll(loadI18nAndRo);
beforeEach(() => {
  localStorage.clear();
  restart();
  resetMeasure("response");
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  container = document.createElement("div");
  document.body.appendChild(container);
  host = createRoot(container);
  sent.length = 0;
  downloads.length = 0;
});
afterEach(() => {
  act(() => host.unmount());
  container.remove();
});

describe("Újraindítás után", () => {
  it("ugyanaz a mérés: a kikapcsolt szűrő kikapcsolva marad, és az alkalmazásból kimarad", () => {
    ingest(result({ recomputed: false }));
    toggle(1);
    restart();
    expect(room().bandOff).toEqual(ROOM_BANDS_ALL_ON);
    ingest(result());
    expect(room().bandOff.common).toEqual([1]);
    act(() => store().applyRoomCorrection(0));
    expect(sent.find((m) => m.type === "apply_measurement")).toMatchObject({ bands: [CUT60, CUT1K] });
  });

  it("külön bal / jobb lista és az alkalmazáskori kiválasztás is visszajön", () => {
    const split = result({ bands_left: [CUT60, BOOST300], bands_right: [CUT1K] });
    ingest(split);
    toggle(0, "right");
    act(() => store().setRoomEqMode("split"));
    act(() => store().applyRoomCorrection(0));
    toggle(1, "left");
    restart();
    ingest(split);
    expect(room().bandOff).toEqual({ common: [], left: [1], right: [0] });
    expect(room().appliedBandOff).toEqual({ common: [], left: [], right: [0] });
  });

  it("megváltozott javaslatnál (célgörbe, újabb program) a párosítás dönt", () => {
    ingest(result());
    toggle(1);
    toggle(2);
    restart();
    ingest(result({ bands: [peak(120, -2), CUT60, peak(306, 2.4)] }));
    expect(room().bandOff.common).toEqual([2]);
    // a párját vesztett szűrő a tárból is kikerült
    restart();
    ingest(result());
    expect(room().bandOff.common).toEqual([1]);
  });

  it.each([
    ["másik mérési idő", [point(1, { measured_at: T0 + 500 })]],
    ["több pont", [point(1), point(2)]],
  ])("más mérésnél (%s) minden be, és a bejegyzés törlődik", (_n, points) => {
    ingest(result());
    toggle(1);
    restart();
    ingest(result({ points }));
    expect(room().bandOff).toEqual(ROOM_BANDS_ALL_ON);
    expect(localStorage.getItem(KEY)).toBeNull();
  });

  it("mindent visszakapcsolva nem marad bejegyzés", () => {
    ingest(result());
    toggle(1);
    expect(localStorage.getItem(KEY)).not.toBeNull();
    act(() => store().setAllRoomBandsOn());
    expect(localStorage.getItem(KEY)).toBeNull();
  });

  it("mérési idő nélküli motornál nincs mentés, a kiválasztás a munkamenetig él", () => {
    const old = result({ points: [point(1, { measured_at: undefined })] });
    ingest(old);
    toggle(1);
    expect(localStorage.getItem(KEY)).toBeNull();
    ingest(old);
    expect(room().bandOff.common).toEqual([1]);
    restart();
    ingest(old);
    expect(room().bandOff).toEqual(ROOM_BANDS_ALL_ON);
  });

  it("sérült bejegyzés: minden be, hiba nélkül", () => {
    ingest(result());
    toggle(1);
    const good = JSON.parse(localStorage.getItem(KEY)!) as Record<string, unknown>;
    const bad = [
      "{nem json",
      "5",
      JSON.stringify({ ...good, v: 2 }),
      JSON.stringify({ ...good, lists: null }),
      JSON.stringify({ ...good, lists: { bands: [null, null, null] } }),
      JSON.stringify({ ...good, bandOff: { common: [-1, 7, 1.5, "1", null], left: 3 } }),
    ];
    for (const raw of bad) {
      localStorage.setItem(KEY, raw);
      restart();
      ingest(result());
      expect(room().bandOff, raw).toEqual(ROOM_BANDS_ALL_ON);
      expect(localStorage.getItem(KEY), raw).toBeNull();
    }
  });
});

describe("Mérés és törlés", () => {
  it("új pont mérésekor minden be, a tárban is", () => {
    ingest(result());
    toggle(1);
    ingest(result({ recomputed: false, points: [point(1), point(2)] }));
    expect(room().bandOff).toEqual(ROOM_BANDS_ALL_ON);
    expect(localStorage.getItem(KEY)).toBeNull();
  });

  it("másik ablakban felvett új pont (nyitott felület, újraszámolt eredmény): minden be, a tárban is", () => {
    ingest(result());
    toggle(1);
    ingest(result({ points: [point(1), point(2)] }));
    expect(room().bandOff).toEqual(ROOM_BANDS_ALL_ON);
    expect(localStorage.getItem(KEY)).toBeNull();
  });

  it("pont törlése után a kiválasztás a megmaradt mérésé, újraindítás után is", () => {
    ingest(result({ points: [point(1), point(2)] }));
    toggle(1);
    ingest(result({ points: [point(2)] }));
    expect(room().bandOff.common).toEqual([1]);
    restart();
    ingest(result({ points: [point(2)] }));
    expect(room().bandOff.common).toEqual([1]);
  });

  it("az összes pont törlése (saját vagy másik ablakból) a bejegyzést is törli", () => {
    ingest(result());
    toggle(1);
    cleared();
    expect(localStorage.getItem(KEY)).toBeNull();
    expect(room().bandOff).toEqual(ROOM_BANDS_ALL_ON);
  });

  it("betöltött fájl mellett is törlődik, ha a motor pontjai elfogytak; a fájl kiválasztása marad", () => {
    ingest(result());
    toggle(1);
    act(() => store().loadSavedMeasurement(result(), "common", undefined, { common: [0] }));
    cleared();
    expect(localStorage.getItem(KEY)).toBeNull();
    expect(room().loadedFromFile).toBe(true);
    expect(room().bandOff.common).toEqual([0]);
  });

  it("visszautasított törlés után a motor mérésével a kiválasztás is visszajön", () => {
    ingest(result());
    toggle(1);
    act(() => store().clearMeasurementPoints());
    expect(room().bandOff).toEqual(ROOM_BANDS_ALL_ON);
    ingest(result());
    expect(room().bandOff.common).toEqual([1]);
  });

  it("egy másik ablak, ahol minden be van kapcsolva, újraszámoláskor nem írja felül a bejegyzést", () => {
    ingest(result()); // ez az ablak: minden be
    const other = JSON.stringify({
      v: 1,
      meas: `1@${T0 + 1}/40`,
      lists: { bands: [CUT60, BOOST300, CUT1K] },
      bandOff: { common: [1], left: [], right: [] },
      appliedBandOff: ROOM_BANDS_ALL_ON,
    });
    localStorage.setItem(KEY, other);
    ingest(result({ bands: [CUT60, CUT1K] }));
    expect(room().bandOff).toEqual(ROOM_BANDS_ALL_ON);
    expect(localStorage.getItem(KEY)).toBe(other);
  });
});

describe("Mentett mérésfájl", () => {
  async function save(): Promise<Record<string, unknown>> {
    show(<Panel />);
    click(q("btn-room-adv-toggle"));
    await clickAsync(q("btn-room-save-session"));
    return JSON.parse(downloads.at(-1)!) as Record<string, unknown>;
  }
  const load = (data: unknown) =>
    act(() => {
      const d = data as MeasurementResultMessage & { eq_mode?: "common"; filters_off?: unknown };
      store().loadSavedMeasurement(d, d.eq_mode, undefined, d.filters_off);
    });

  it("a kikapcsolt szűrők a fájlba kerülnek, és a párbeszédablak betöltéskor visszaállítja őket", async () => {
    ingest(result());
    toggle(1);
    const data = await save();
    expect(data.filters_off).toEqual({ common: [1], left: [], right: [] });
    restart();
    localStorage.clear();
    act(() => {
      useSystemStore.getState().openModal("roomCorrection");
      store().setRoomStep(1);
    });
    show(<RoomCorrectionDialog />);
    const input = document.querySelector<HTMLInputElement>('input[type="file"][accept=".json"]')!;
    const text = JSON.stringify(data);
    const file = new File([text], "meres.json", { type: "application/json" });
    Object.defineProperty(file, "text", { value: async () => text });
    Object.defineProperty(input, "files", { value: [file], configurable: true });
    await act(async () => {
      input.dispatchEvent(new Event("change", { bubbles: true }));
      await new Promise((r) => setTimeout(r, 0));
    });
    expect(room().loadedFromFile).toBe(true);
    expect(room().bandOff.common).toEqual([1]);
    expect(localStorage.getItem(KEY)).toBeNull(); // a fájl mérése nem a motoré
  });

  it("minden bekapcsolva: nincs mező, a fájlból jött régi érték sem marad benne", async () => {
    load({ ...result(), filters_off: { common: [1] } });
    act(() => store().setAllRoomBandsOn());
    expect("filters_off" in (await save())).toBe(false);
  });

  it.each([undefined, null, "x", [1], { common: "1" }, { common: [9, -1, 0.5] }])(
    "régi vagy hibás mező (%j): minden be",
    (filters_off) => {
      load({ ...result(), filters_off });
      expect(room().bandOff).toEqual(ROOM_BANDS_ALL_ON);
    }
  );

  it("a fájlban kikapcsolt szűrő nem kapcsol ki semmit a motor saját mérésében", () => {
    // egyező azonosítójú és idejű pont is lehet benne: a fájl akkor sem a motor mostani mérése
    load({ ...result(), filters_off: { common: [1] } });
    toggle(0);
    ingest(result());
    expect(room().loadedFromFile).toBe(false);
    expect(room().bandOff).toEqual(ROOM_BANDS_ALL_ON);
  });

  it("a motor mérésére visszatérve annak a saját kiválasztása él", () => {
    ingest(result());
    toggle(2);
    load({ ...result({ points: [point(7)] }), filters_off: { common: [0] } });
    toggle(1);
    ingest(result());
    expect(room().bandOff.common).toEqual([2]);
  });
});

it("carryRoomBandOff: változatlan listánál két azonos frekvenciájú szűrő sem cserélődik fel", () => {
  const lists = { bands: [peak(100, -3), peak(100, -5)] };
  const again = { bands: [peak(100.01, -3.01), peak(100.01, -5)] };
  expect(carryRoomBandOff(lists, again, { ...ROOM_BANDS_ALL_ON, common: [1] }).common).toEqual([1]);
});
