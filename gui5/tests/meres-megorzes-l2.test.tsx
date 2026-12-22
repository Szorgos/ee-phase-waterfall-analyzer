/**
 * N8 / L2: a megőrzött szobamérés a felületen (valódi nézetek, párbeszédablak és tárolók; elkapott
 * `sendEngineMessage`, a motor válasza a valódi üzenet-feldolgozón át).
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

import { RoomCorrectionDialog } from "@/components/dialogs/RoomCorrectionDialog";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useMicStore } from "@/store/micStore";
import { useSystemStore } from "@/store/systemStore";
import { ROOM_VERIFY_CAP, useToolsStore } from "@/store/toolsStore";
import { clickAsync, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const tt = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);
const NOW = new Date(2026, 11, 22, 14, 30).getTime();
const sec = (y: number, mo: number, d: number, h: number, mi: number) => new Date(y, mo - 1, d, h, mi).getTime() / 1000;
const DEC20 = sec(2026, 12, 20, 18, 40);

/** Dátum és idő a futtató környezet magyar formátumában (az ICU-adat gépenként eltérhet). */
const when = (s: number) => {
  const d = new Date(s * 1000);
  const hm = [d.getHours(), d.getMinutes()].map((n) => String(n).padStart(2, "0")).join(":");
  return `${d.toLocaleDateString("hu", { year: "numeric", month: "2-digit", day: "2-digit" })} ${hm}`;
};

type P = MeasurementResultMessage["points"][number];
const point = (id: number, over: Partial<P> = {}): P => ({
  id,
  snr_db: 40 + id,
  peak_db: -12,
  has_ir: true,
  measured_at: DEC20,
  mic_id: "mic-a",
  mic_name: "USB mérőmikrofon",
  ...over,
});

/** A motor eredménye a csatlakozáskori lekérésre (visszatöltött mérés). */
function restored(points: P[], over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  const freqs = [20, 100, 1000, 10000];
  const flat = freqs.map(() => 0);
  return {
    type: "measurement_result",
    channel: "both",
    snr_db: 42,
    peak_db: -12,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 40,
    point_count: points.length,
    points,
    freqs,
    measured_dbs: flat,
    target_dbs: flat,
    bands: [],
    delay_ms: 0,
    inverted: false,
    recomputed: true,
    output_name: "Külső DAC",
    restored: true,
    save_state: "saved",
    tune: { target: "room_balanced", target_bass_db: 4, target_treble_db: -3, target_knee_hz: 160, smoothing: "var" },
    ...over,
  };
}
/** Ugyanez egy régebbi motortól: a megőrzés mezői nélkül. */
function legacy(over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  const m = restored([{ id: 1, snr_db: 41, peak_db: -12, has_ir: true }], over);
  for (const k of ["output_name", "restored", "save_state", "tune"] as const) if (!(k in over)) delete m[k];
  return m;
}

const ingest = (m: unknown) => act(() => useToolsStore.getState().ingestServerMessage(m as ServerMessage));
const text = (id: string) => q(id)?.textContent ?? null;
const room = () => useToolsStore.getState().room;
const sinks = (current: string) =>
  act(() =>
    useDspStore.setState({
      currentSink: current,
      outputSinks: [
        { name: "dac", desc: "Külső DAC" },
        { name: "hdmi", desc: "Tévé" },
      ],
    })
  );

const INITIAL = { dsp: useDspStore.getState(), tools: useToolsStore.getState(), mic: useMicStore.getState(), sys: useSystemStore.getState() };
let container: HTMLDivElement;
let host: Root;

beforeAll(loadI18nAndRo);
beforeEach(() => {
  vi.useFakeTimers({ now: NOW, toFake: ["Date", "setTimeout", "clearTimeout"] });
  useDspStore.setState(INITIAL.dsp, true);
  useToolsStore.setState(INITIAL.tools, true);
  useMicStore.setState(INITIAL.mic, true);
  useSystemStore.setState(INITIAL.sys, true);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useDspStore.setState({ caps: ["room_analysis", ROOM_VERIFY_CAP, "mic_cal_store", "measurement_persist"], admin: true });
  sinks("dac");
  resetMeasure("response");
  container = document.createElement("div");
  document.body.appendChild(container);
  host = createRoot(container);
  renderMeasure(host);
  act(() => useToolsStore.getState().syncMeasurementPoints());
  sent.length = 0;
  downloads.length = 0;
});
afterEach(() => {
  act(() => host.unmount());
  container.remove();
  vi.useRealTimers();
});

describe("Korábbi mérés sor", () => {
  it("dátummal, mikrofonnal, kimenettel; a „Frissítve” a mérés valódi ideje", () => {
    ingest(restored([point(1, { cal_id: "c1" }), point(2, { cal_id: "c1" })]));
    expect(text("meas-stored-line")).toBe(
      `Korábbi mérés: 2 pont · ${when(DEC20)} · mikrofon: USB mérőmikrofon · kimenet: Külső DAC · kalibrálva`
    );
    expect(when(DEC20)).toMatch(/2026.*12.*20.* 18:40$/);
    expect(text("meas-status")).toBe(`Frissítve ${when(DEC20)}`);
    expect(q("meas-stored-warn-old")).toBeNull();
    expect(q("meas-stored-warn-output")).toBeNull();
    expect(sent).toEqual([]); // a visszatöltés semmit nem alkalmaz és nem küld
  });

  it("több napon át mért pontoknál az első és az utolsó idő", () => {
    ingest(restored([point(1), point(2, { measured_at: sec(2026, 12, 21, 9, 5) })]));
    expect(text("meas-stored-line")).toContain(`${when(DEC20)} – ${when(sec(2026, 12, 21, 9, 5))}`);
    expect(text("meas-stored-line")).not.toContain("kalibrálva");
  });

  it("ismeretlen idő, mikrofon és kimenet: csak azt írja ki, amit tud", () => {
    ingest(restored([{ id: 1, snr_db: 40, peak_db: -10 }], { output_name: undefined }));
    expect(text("meas-stored-line")).toBe("Korábbi mérés: 1 pont · az ideje nem ismert");
    expect(text("meas-status")).toBe("");
  });

  it("régi motor: csatlakozáskor nincs sor, figyelmeztetés és „Frissítve” idő sem", () => {
    ingest(legacy());
    expect(room().result).not.toBeNull();
    expect(q("meas-stored")).toBeNull();
    expect(text("meas-status")).toBe("");
  });

  it("régi motor: a most készült mérés ideje ismert, és az újraszámolás nem írja át", () => {
    ingest(legacy({ recomputed: false }));
    expect(text("meas-status")).toBe("Frissítve 14:30");
    vi.setSystemTime(NOW + 600_000);
    ingest(legacy());
    expect(text("meas-status")).toBe("Frissítve 14:30");
  });

  it("mai, ebben a futásban készült mérésnél nincs „Korábbi mérés” sor", () => {
    ingest(restored([point(1, { measured_at: NOW / 1000 - 60 })], { restored: undefined, recomputed: false }));
    expect(q("meas-stored")).toBeNull();
    expect(text("meas-status")).toBe("Frissítve 14:29");
  });

  it("a böngésző mostani kalibrációja nem kerül a visszatöltött mérés mellé", async () => {
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, cal: { fileName: "mostani.txt", parsed: { ok: true, points: [] } } as never } })));
    ingest(restored([point(1)]));
    expect(room().result?.cal_file).toBeNull();
    await clickAsync(q("meas-details"));
    expect(text("meas-summary")).not.toContain("mostani.txt");
    expect(text("meas-summary")).not.toContain(tt("rw.resultCalNone"));
  });
});

describe("figyelmeztetések a nézetben", () => {
  it("30 napnál régebbi mérés", () => {
    ingest(restored([point(1, { measured_at: NOW / 1000 - 34 * 86400 - 60 })]));
    expect(text("meas-stored-warn-old")).toBe("Ez a mérés 34 napos. Ha azóta változott a szoba vagy a hangfal, mérj újra.");
    ingest(restored([point(1, { measured_at: NOW / 1000 - 29 * 86400 })]));
    expect(q("meas-stored-warn-old")).toBeNull();
  });

  it("más kimenet; ismeretlen mostani kimenetnél nincs állítás", () => {
    ingest(restored([point(1)]));
    sinks("hdmi");
    expect(text("meas-stored-warn-output")).toBe(tt("meas.stored.warnOutput", { name: "Külső DAC" }));
    sinks("ismeretlen");
    expect(q("meas-stored-warn-output")).toBeNull();
  });

  it("régi számítás", () => {
    ingest(restored([point(1)], { algo_old: true }));
    expect(text("meas-stored-warn-algo")).toBe(tt("meas.stored.warnAlgo"));
  });

  it.each([
    ["failed", "meas.save.failed"],
    ["full", "meas.save.full"],
  ] as const)("mentés: %s; sikeres mentés után eltűnik", (state, key) => {
    ingest(restored([point(1)], { save_state: undefined }));
    expect(q("meas-stored-warn-save")).toBeNull(); // amíg a mentés tart, nincs mező: ez nem hiba
    ingest(restored([point(1)], { save_state: state }));
    expect(text("meas-stored-warn-save")).toBe(tt(key));
    ingest(restored([point(1)]));
    expect(q("meas-stored-warn-save")).toBeNull();
  });

  it.each([
    ["corrupt", "meas.save.corrupt"],
    ["newer_version", "meas.save.newer"],
  ] as const)("nem betölthető mentés: %s (pont nélkül, NO_POINTS mellett)", (state, key) => {
    ingest({ type: "measurement_error", step_id: "analysis", error: "NO_POINTS", save_state: state });
    expect(q("meas-empty")).not.toBeNull();
    expect(text("meas-stored-warn-save")).toBe(tt(key));
    expect(room().measureError).toBeNull();
  });
});

describe("hozzáadás a párbeszédablakban", () => {
  const openDialog = () => {
    act(() => {
      useToolsStore.getState().prepareNextPoint();
      useSystemStore.setState({ activeModal: "roomCorrection" });
      host.render(<RoomCorrectionDialog />);
    });
  };
  const today = { measured_at: NOW / 1000 - 3600 };
  const mics = (def: string) =>
    ingest({
      type: "audio_devices",
      available: true,
      inputs: [
        { id: "mic-a", name: "USB mérőmikrofon", default: def === "mic-a" },
        { id: "mic-b", name: "Webkamera", default: def === "mic-b" },
      ],
    });

  it("azonos eszköz, mai pontok: nincs figyelmeztetés, a hozzáadás az alapválasztás", () => {
    mics("mic-a");
    ingest(restored([point(1, today)]));
    openDialog();
    expect(q("room-append-warnings")).toBeNull();
    expect((q("room-append-yes") as HTMLInputElement).checked).toBe(true);
  });

  it("más mikrofon (az alapértelmezett eszköz a motor listájából)", () => {
    mics("mic-b");
    ingest(restored([point(1, today)]));
    openDialog();
    expect(text("room-append-warnings")).toBe(tt("meas.append.warnMic"));
  });

  it("más kalibráció, a fájl nevével", () => {
    mics("mic-a");
    useMicStore.setState({ items: [{ id: "c1", file_name: "umik-90.txt" }] as never });
    ingest(restored([point(1, { ...today, cal_id: "c1" })]));
    openDialog();
    expect(text("room-append-warnings")).toBe(tt("meas.append.warnCalFile", { file: "umik-90.txt" }));
  });

  it("napokkal korábbi pontok: figyelmeztet, és az új sorozat az alapválasztás", () => {
    mics("mic-a");
    ingest(restored([point(1, { measured_at: NOW / 1000 - 3 * 86400 - 60 })]));
    openDialog();
    expect(text("room-append-warnings")).toBe(tt("meas.append.warnDays", { n: 3 }));
    expect((q("room-append-no") as HTMLInputElement).checked).toBe(true);
  });

  it("régi számítás: figyelmeztet, és az új sorozat az alapválasztás", () => {
    mics("mic-a");
    ingest(restored([point(1, today)], { algo_old: true }));
    openDialog();
    expect(text("room-append-warnings")).toBe(tt("meas.stored.warnAlgo"));
    expect((q("room-append-no") as HTMLInputElement).checked).toBe(true);
  });

  it("régi motor: nem ismert eszközre és korra nincs állítás", () => {
    mics("mic-b");
    ingest(legacy());
    openDialog();
    expect(q("room-append-warnings")).toBeNull();
    expect((q("room-append-yes") as HTMLInputElement).checked).toBe(true);
  });

  it("ellenőrző mérésnél újraindítás után is jelzi a más mikrofont", () => {
    mics("mic-b");
    ingest(restored([point(1, today)]));
    expect(room().rawMeasureMic).toBeNull();
    act(() => useToolsStore.getState().setRoomVerifyMode(true));
    act(() => {
      useSystemStore.setState({ activeModal: "roomCorrection" });
      host.render(<RoomCorrectionDialog />);
    });
    expect(text("room-verify-mic-mismatch")).toBe(tt("verify.micMismatch"));
  });
});

describe("törlés", () => {
  const dialogText = () => document.querySelector('[role="alertdialog"]')?.textContent ?? "";
  const dialogButton = (label: string) =>
    [...document.querySelectorAll('[role="alertdialog"] button')].find((b) => b.textContent === label) as HTMLElement;

  it("összes törlése: csak megerősítés után küld, a korrekcióhoz nem nyúl", async () => {
    ingest(restored([point(1), point(2), point(3)]));
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, applied: true } })));
    await clickAsync(q("btn-meas-delete-all"));
    expect(dialogText()).toContain("Mind a 3 pont véglegesen törlődik. A beállított korrekció megmarad.");
    expect(dialogText()).not.toContain(tt("meas.deleteAllVerify"));
    await clickAsync(dialogButton(tt("common.cancel")));
    expect(sent).toEqual([]);
    expect(room().points).toHaveLength(3);

    await clickAsync(q("btn-meas-delete-all"));
    await clickAsync(dialogButton(tt("meas.deleteAll")));
    expect(sent).toEqual([{ type: "measurement_clear_points" }]);
    ingest({ type: "measurement_points_updated", point_count: 0, points: [] });
    expect(q("meas-empty")).not.toBeNull();
    expect(room().applied).toBe(true);
  });

  it("másik ablakból törölték az összeset: itt is üres a nézet, az ellenőrző adatok is eltűnnek, kérés nem megy ki", () => {
    ingest(restored([point(1), point(2)], { verify_point_count: 1, verify_points: [{ id: 9, snr_db: 40, peak_db: -12 }] }));
    act(() =>
      useToolsStore.setState((s) => ({
        room: { ...s.room, applied: true, verifyChannel: "left", refineAppliedRound: 1, appendNextPoint: true },
      }))
    );
    ingest({ type: "measurement_points_updated", point_count: 0, points: [] });
    expect(q("meas-empty")).not.toBeNull();
    expect(q("meas-stored")).toBeNull();
    expect(room()).toMatchObject({ points: [], result: null, verifyChannel: null, refineAppliedRound: null, appendNextPoint: false });
    expect(room().applied).toBe(true);
    expect(sent).toEqual([]);
  });

  it("másik ablakból törölték az összeset: a fájlból betöltött mérés itt megmarad", () => {
    ingest(restored([point(1), point(2)]));
    act(() => useToolsStore.setState((s) => ({ room: { ...s.room, loadedFromFile: true } })));
    ingest({ type: "measurement_points_updated", point_count: 0, points: [] });
    expect(room().points).toHaveLength(2);
    expect(room().loadedFromFile).toBe(true);
    expect(q("meas-empty")).toBeNull();
  });

  it("vendég kliensnél nincs egyetlen törlőgomb sem", async () => {
    act(() => useDspStore.setState({ admin: false }));
    ingest(restored([point(1)], { verify_point_count: 1, verify_points: [{ id: 9, snr_db: 40, peak_db: -12 }] }));
    expect(q("btn-meas-delete-all")).toBeNull();
    expect(q("meas-verify-point-9")).not.toBeNull();
    expect(q("meas-verify-delete-9")).toBeNull();
    await clickAsync(q("meas-point-menu-1"));
    expect(q("meas-point-rename-1")).not.toBeNull();
    expect(q("meas-point-delete-1")).toBeNull();
  });

  it("a motor elutasítja (közben visszavont jog): üzenet, a pontok visszajönnek, nem mérési hiba", () => {
    const toast = vi.fn();
    useSystemStore.setState({ showToast: toast });
    ingest(restored([point(1), point(2)]));
    act(() => useToolsStore.getState().clearMeasurementPoints());
    ingest({ type: "measurement_error", step_id: "auth", error: "UNAUTHORIZED", message: "x" });
    expect(toast).toHaveBeenCalledWith(tt("meas.deleteDenied"), "error");
    expect(sent.at(-1)).toEqual({ type: "measurement_recompute" });
    expect(room().measureError).toBeNull();
    ingest(restored([point(1), point(2)]));
    expect(room().points).toHaveLength(2);
  });
});

describe("a célgörbe csúszkái a motor `tune` mezőjéből", () => {
  const tune = { target: "room_warm", target_bass_db: 6.5, target_treble_db: -1.5, target_knee_hz: 125, smoothing: 6 } as const;
  const sliders = () => {
    const r = room();
    return [r.target, r.bassDb, r.trebleDb, r.kneeHz, r.smoothing];
  };

  it("újratöltés után a valódi értéket mutatják", () => {
    ingest(restored([point(1)], { tune }));
    expect(sliders()).toEqual(["room_warm", 6.5, -1.5, 125, 6]);
    expect((q("room-bass-slider") as HTMLInputElement).value).toBe("6.5");
    expect(sent).toEqual([]);
  });

  it("húzás közben a motor korábbi értéke nem írja vissza, a visszaigazolás után ismét a motoré él", () => {
    ingest(restored([point(1)], { tune }));
    act(() => useToolsStore.getState().updateRoomTune({ bassDb: 2 }));
    ingest(restored([point(1)], { tune }));
    expect(room().bassDb).toBe(2);
    act(() => vi.advanceTimersByTime(100));
    expect(sent.at(-1)).toMatchObject({ type: "measurement_recompute", target_bass_db: 2 });
    ingest(restored([point(1)], { tune }));
    expect(room().bassDb).toBe(2);
    ingest(restored([point(1)], { tune: { ...tune, target_bass_db: 2 } }));
    ingest(restored([point(1)], { tune: { ...tune, target_bass_db: -3 } })); // másik ablak állította
    expect(room().bassDb).toBe(-3);
  });

  it("ismeretlen célgörbe vagy simítás és régi motor: a csúszka marad", () => {
    ingest(restored([point(1)], { tune: { target: "ismeretlen", smoothing: 24 } }));
    ingest(legacy());
    expect(sliders()).toEqual(["room_balanced", 4, -3, 160, "var"]);
  });
});

describe("mérés mentése fájlba", () => {
  it("a fájlban nincs mikrofon-azonosító és mentési állapot; betöltve a mérés ideje látszik", async () => {
    ingest(restored([point(1)], { save_state: "failed" }));
    await clickAsync(q("btn-room-adv-toggle"));
    await clickAsync(q("btn-room-save-session"));
    const data = JSON.parse(downloads[0]!);
    expect(downloads[0]).not.toContain("mic-a");
    expect(data).not.toHaveProperty("save_state");
    expect(data).not.toHaveProperty("restored");
    act(() => useToolsStore.getState().loadSavedMeasurement(data));
    expect(text("meas-status")).toBe(`Frissítve ${when(DEC20)}`);
    expect(q("meas-stored-warn-save")).toBeNull();
    expect(q("btn-meas-delete-all")).toBeNull();
  });
});
