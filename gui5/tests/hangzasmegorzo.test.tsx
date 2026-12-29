/**
 * „Hangzást megőrző” szobacél (`room_preserve`) a Korrekció panelen és a mérés indításánál: kalibráció nélkül
 * automatikusan ezzel indul az új sorozat (felhasználói választást nem ír felül, kalibrált új sorozatnál visszaáll
 * `room_balanced`-ra), letiltott hatástalan csúszkák, a motor `tune` mezőjének és a mentett fájlnak az átvétele.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementResultMessage, ServerMessage } from "@/ws/protocol";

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

import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useMicStore } from "@/store/micStore";
import { ROOM_TARGET_DEFAULTS, useToolsStore } from "@/store/toolsStore";
import { choose, clickAsync, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const initial = useToolsStore.getState().room;
const freqs = [20, 100, 1000, 10000];

function result(over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 42,
    peak_db: -12,
    recommended_preamp_db: -3,
    correction_max_hz: 500,
    point_count: 1,
    points: [{ id: 1, snr_db: 41, peak_db: -12, has_ir: true }],
    freqs,
    measured_dbs: [1, 6, 0, -2],
    target_dbs: [2, 1, 0, -2],
    bands: [{ freq: 100, gain: -5, q: 4, type: 0, enabled: true }],
    ...over,
  } as unknown as MeasurementResultMessage;
}

let host: HTMLDivElement;
let root: Root;

function show(res: MeasurementResultMessage, loadedFromFile = false): void {
  act(() => useToolsStore.setState({ room: { ...initial, result: res, loadedFromFile, pointCount: 1 } }));
  renderMeasure(root);
}
const room = () => useToolsStore.getState().room;
const recomputes = () => sent.filter((m) => m.type === "measurement_recompute");
const starts = () => sent.filter((m) => m.type === "start_measurement");
const slider = (id: string) => q(id) as HTMLInputElement;
const fakeCal = {
  fileName: "sajat.txt",
  parsed: {
    ok: true as const,
    points: [
      { freq: 20, db: 0 },
      { freq: 1000, db: 0 },
      { freq: 20000, db: 0 },
    ],
  },
};

describe("room_preserve: hangzást megőrző cél", () => {
  beforeAll(loadI18nAndRo);
  beforeEach(() => {
    sent.length = 0;
    downloads.length = 0;
    useAppStore.setState({ lang: "hu" });
    useDspStore.setState({ caps: [] });
    useMicStore.setState({ bindings: {}, loaded: false });
    resetMeasure();
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
  });
  afterEach(() => {
    act(() => root.unmount());
    host.remove();
    act(() => useToolsStore.setState({ room: initial }));
    useDspStore.setState({ caps: [] });
    useMicStore.setState({ bindings: {}, loaded: false });
  });

  it("kalibráció nélkül az új sorozat room_preserve-vel indul, jelzi a felületen; más célra váltva marad a figyelmeztetés", async () => {
    act(() => useToolsStore.getState().startMeasurement());
    expect(starts()).toHaveLength(1);
    expect(starts()[0]).toMatchObject({
      target: "room_preserve",
      target_bass_db: 0,
      target_treble_db: 0,
      target_knee_hz: 160,
    });
    expect(room()).toMatchObject({ target: "room_preserve", targetAuto: true, bassDb: 0, trebleDb: 0, kneeHz: 160 });

    renderMeasure(root);
    act(() =>
      useToolsStore.getState().ingestServerMessage(
        result({
          tune: { target: "room_preserve", target_bass_db: 0, target_treble_db: 0, target_knee_hz: 160, smoothing: "var" },
        } as Partial<MeasurementResultMessage>) as unknown as ServerMessage
      )
    );
    expect(room().targetAuto).toBe(true);
    expect(q("room-preserve-rec")).toBeNull();
    expect(q("room-preserve-help")!.textContent).toContain(translate("hu", "rw.preserveHelp"));
    expect(q("room-preserve-auto-note")!.textContent).toContain(translate("hu", "rw.preserveAutoNote"));
    expect(slider("room-bass-slider").disabled).toBe(true);
    expect(slider("room-treble-slider").disabled).toBe(true);
    expect(slider("room-headroom-slider").disabled).toBe(false);

    // Felhasználói váltás másik célra: megjelenik a figyelmeztetés és a gomb
    await clickAsync(q("btn-room-adv-toggle"));
    choose(q("room-target-select"), "room_balanced");
    expect(room()).toMatchObject({ target: "room_balanced", targetAuto: false });
    expect(q("room-preserve-auto-note")).toBeNull();
    expect(q("room-preserve-rec")).not.toBeNull();
    expect(slider("room-bass-slider").disabled).toBe(false);

    // A gombbal visszakapcsolva kézi választás lesz (nincs automatikus megjegyzés)
    await clickAsync(q("btn-room-preserve"));
    expect(recomputes()).toHaveLength(2);
    expect(recomputes()[1]).toMatchObject({ target: "room_preserve", target_bass_db: 0, target_treble_db: 0 });
    expect(room()).toMatchObject({ target: "room_preserve", targetAuto: false });
    expect(q("room-preserve-rec")).toBeNull();
    expect(q("room-preserve-auto-note")).toBeNull();
  });

  it("felhasználói választást nem ír felül kalibráció nélküli új sorozatnál", () => {
    act(() => useToolsStore.getState().setRoomTargetPreset("room_balanced"));
    act(() => useToolsStore.getState().startMeasurement());
    expect(starts()[0]).toMatchObject({ target: "room_balanced", target_bass_db: 4, target_treble_db: -3 });
    expect(room()).toMatchObject({ target: "room_balanced", targetAuto: false });

    // applyRoomTargetParams és updateRoomTune (csúszka) is felhasználói választás
    act(() => useToolsStore.setState({ room: initial }));
    act(() =>
      useToolsStore.getState().applyRoomTargetParams({ target: "flat", bassDb: 0, trebleDb: 0, kneeHz: 160 })
    );
    act(() => useToolsStore.getState().startMeasurement());
    expect(starts()[1]).toMatchObject({ target: "flat" });

    act(() => useToolsStore.setState({ room: initial }));
    act(() => useToolsStore.getState().updateRoomTune({ bassDb: 2 }, false));
    act(() => useToolsStore.getState().startMeasurement());
    expect(starts()[2]).toMatchObject({ target: "room_balanced", target_bass_db: 2 });
  });

  it("kalibrált mérés room_balanced-dal indul, és egy automatikus room_preserve után is visszaáll rá", () => {
    // Kalibrált új sorozat (mic_cal_store úton)
    useDspStore.setState({ caps: ["mic_cal_store"] });
    useMicStore.setState({ bindings: { "pc:default": "c".repeat(64) }, loaded: true });
    act(() => useToolsStore.getState().startMeasurement());
    expect(starts()[0]).toMatchObject({
      target: "room_balanced",
      target_bass_db: ROOM_TARGET_DEFAULTS.room_balanced.bassDb,
      target_treble_db: ROOM_TARGET_DEFAULTS.room_balanced.trebleDb,
      cal_id: "c".repeat(64),
    });

    // Kalibráció nélkül indul → automatikus room_preserve; utána kalibrált új sorozat → visszaáll room_balanced-ra
    useMicStore.setState({ bindings: {}, loaded: true });
    act(() => useToolsStore.getState().startMeasurement());
    expect(starts()[1]).toMatchObject({ target: "room_preserve", target_bass_db: 0, target_treble_db: 0 });
    expect(room()).toMatchObject({ target: "room_preserve", targetAuto: true });

    // Régi (cal_points) kalibrációval is visszaáll
    useDspStore.setState({ caps: [] });
    act(() => useToolsStore.setState({ room: { ...room(), cal: fakeCal } }));
    act(() => useToolsStore.getState().startMeasurement());
    expect(starts()[2]).toMatchObject({
      target: "room_balanced",
      target_bass_db: ROOM_TARGET_DEFAULTS.room_balanced.bassDb,
      target_treble_db: ROOM_TARGET_DEFAULTS.room_balanced.trebleDb,
    });
    expect(room()).toMatchObject({ target: "room_balanced", targetAuto: true });

    // Kézzel választott room_preserve viszont kalibrált új sorozatnál sem áll vissza
    act(() => useToolsStore.getState().setRoomTargetPreset("room_preserve"));
    act(() => useToolsStore.getState().startMeasurement());
    expect(starts()[3]).toMatchObject({ target: "room_preserve" });
    expect(room()).toMatchObject({ target: "room_preserve", targetAuto: false });
  });

  it("folytatott sorozat, ellenőrző mérés, összeg-mérés és telefonos mikrofon nem vált célt", () => {
    useDspStore.setState({ caps: ["room_verify", "measure_sum"] });

    // Folytatott sorozat (append)
    act(() => useToolsStore.setState({ room: { ...initial, appendNextPoint: true } }));
    act(() => useToolsStore.getState().startMeasurement());
    expect(starts()[0]).toMatchObject({ target: "room_balanced", append: true });

    // Ellenőrző mérés (verify)
    act(() => useToolsStore.setState({ room: { ...initial, appendNextPoint: false } }));
    act(() => useToolsStore.getState().startMeasurement({ verify: true }));
    expect(starts()[1]).toMatchObject({ target: "room_balanced", verify: true });

    // Összeg-mérés (sum)
    act(() => useToolsStore.getState().startMeasurement({ verify: true, sum: true }));
    expect(starts()[2]).toMatchObject({ target: "room_balanced", channel: "sum", verify: true });

    // Telefonos mikrofon
    act(() => useToolsStore.setState({ room: { ...initial, selectedMicId: "remote:telefon1" } }));
    act(() => useToolsStore.getState().startMeasurement());
    expect(starts()[3]).toMatchObject({ target: "room_balanced", input_device: "remote:telefon1" });
  });

  it("kalibrált, visszatöltött vagy fájlból nyitott mérésnél nincs ajánlás", () => {
    for (const [r, file] of [
      [result({ cal_file: "sajat.txt" }), false],
      [result({ cal_id: "c".repeat(64) }), false],
      [result({ restored: true }), false],
      [result(), true],
    ] as const) {
      show(r, file);
      expect(q("room-preserve-rec")).toBeNull();
    }
  });

  it("a legördülőből választható és visszaváltható, a csúszkák visszaélednek", async () => {
    show(result({ cal_file: "sajat.txt" }));
    await clickAsync(q("btn-room-adv-toggle"));
    const option = () => q("room-target-select")!.querySelector('option[value="room_preserve"]')!.textContent;
    expect(option()).toBe(translate("hu", "rw.targetPreserve"));
    choose(q("room-target-select"), "room_preserve");
    expect(room().target).toBe("room_preserve");
    expect(slider("room-knee-slider").disabled).toBe(true);
    choose(q("room-target-select"), "room_warm");
    expect(room()).toMatchObject({ target: "room_warm", bassDb: 6 });
    expect(slider("room-knee-slider").disabled).toBe(false);
    expect(recomputes().map((m) => (m as { target?: string }).target)).toEqual(["room_preserve", "room_warm"]);
    show(result());
    expect(option()).toBe(translate("hu", "rw.targetPreserveRec"));
  });

  it("a motor `tune` mezőjéből átveszi a célt (újraindítás, másik ablak)", () => {
    renderMeasure(root);
    const ingest = (target: string, over: Partial<MeasurementResultMessage>) =>
      act(() =>
        useToolsStore.getState().ingestServerMessage(
          result({
            ...over,
            tune: { target, target_bass_db: 0, target_treble_db: 0, target_knee_hz: 160, smoothing: 12 },
          } as Partial<MeasurementResultMessage>) as unknown as ServerMessage
        )
      );
    // Saját kérés visszaigazolása: innentől nincs úton lévő állítás, a motor célja az érvényes
    act(() => useToolsStore.getState().setRoomTargetPreset("flat"));
    act(() => useToolsStore.setState({ room: { ...room(), smoothing: 12 } }));
    ingest("flat", { recomputed: true });
    expect(room().target).toBe("flat");
    ingest("room_preserve", { restored: true });
    expect(room().target).toBe("room_preserve");
    expect(q("room-preserve-help")).not.toBeNull();
  });

  it("a mentett fájl viszi a célt; `tune` nélküli régi fájl nem állít át semmit", async () => {
    const tune = { target: "room_preserve", target_bass_db: 0, target_treble_db: 0, target_knee_hz: 160, smoothing: 12 };
    show(result({ tune } as Partial<MeasurementResultMessage>));
    act(() => useToolsStore.setState({ room: { ...room(), target: "room_preserve", bassDb: 0, trebleDb: 0 } }));
    await clickAsync(q("btn-room-adv-toggle"));
    await clickAsync(q("btn-room-save-session"));
    const file = JSON.parse(downloads[0]!) as MeasurementResultMessage;
    expect(file.target_dbs).toEqual([2, 1, 0, -2]);

    act(() => useToolsStore.setState({ room: initial }));
    act(() => useToolsStore.getState().loadSavedMeasurement(file));
    expect(room()).toMatchObject({ target: "room_preserve", bassDb: 0, trebleDb: 0, smoothing: initial.smoothing });
    expect(room().result!.target_dbs).toEqual([2, 1, 0, -2]);

    act(() => useToolsStore.setState({ room: initial }));
    act(() => useToolsStore.getState().loadSavedMeasurement(result()));
    expect(room()).toMatchObject({ target: "room_balanced", bassDb: initial.bassDb, trebleDb: initial.trebleDb });
  });
});
