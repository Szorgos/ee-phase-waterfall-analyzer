/**
 * „Hangzást megőrző” szobacél (`room_preserve`) a Korrekció panelen: választás, ajánlás kalibráció nélküli mérésnél
 * (magától nem kapcsol be), letiltott hatástalan csúszkák, a motor `tune` mezőjének és a mentett fájlnak az átvétele.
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
import { useToolsStore } from "@/store/toolsStore";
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
const slider = (id: string) => q(id) as HTMLInputElement;

describe("room_preserve: hangzást megőrző cél", () => {
  beforeAll(loadI18nAndRo);
  beforeEach(() => {
    sent.length = 0;
    downloads.length = 0;
    useAppStore.setState({ lang: "hu" });
    resetMeasure();
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
  });
  afterEach(() => {
    act(() => root.unmount());
    host.remove();
    act(() => useToolsStore.setState({ room: initial }));
  });

  it("kalibráció nélkül ajánlja, de csak a gombra kapcsol be", async () => {
    show(result());
    expect(q("room-preserve-rec")).not.toBeNull();
    expect(room().target).toBe("room_balanced");
    expect(recomputes()).toHaveLength(0);
    expect(slider("room-bass-slider").disabled).toBe(false);

    await clickAsync(q("btn-room-preserve"));
    expect(recomputes()).toHaveLength(1);
    expect(recomputes()[0]).toMatchObject({ target: "room_preserve", target_bass_db: 0, target_treble_db: 0 });
    expect(q("room-preserve-rec")).toBeNull();
    expect(q("room-preserve-help")!.textContent).toContain(translate("hu", "rw.preserveHelp"));
    expect(slider("room-bass-slider").disabled).toBe(true);
    expect(slider("room-treble-slider").disabled).toBe(true);
    expect(slider("room-headroom-slider").disabled).toBe(false);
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
