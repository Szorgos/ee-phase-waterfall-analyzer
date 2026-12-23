/**
 * K27: a szobamérés négy felületi javítása – brumm-tanács, az „Új mérési sorozat” törlendő pontjai, a zajhiba két
 * teendője, és a telefonos mikrofonnal mért sorozat (felirat, javasolt mélyvágás nélkül).
 * A valódi komponensek és tárolók futnak; a motor üzenetei a `measurement_session.hpp` alakját követik: a telefonos
 * pont `mic_id`-ja `remote:<mic_key>`, a `remote_mic` pedig csak akkor van benne, ha a legutóbbi mérés telefonos volt.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { MeasurementPointSummary, MeasurementResultMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const downloads: string[] = [];
vi.mock("@/dsp/presets", async (orig) => {
  const real = await orig<typeof import("@/dsp/presets")>();
  return { ...real, triggerTextDownload: (_name: string, content: string) => downloads.push(content) };
});
vi.mock("@/ws/session", () => ({
  sendEngineMessage: () => true,
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
}));

import { HumResultInfo } from "@/components/dialogs/MicHumInfo";
import { RoomCorrectionDialog } from "@/components/dialogs/RoomCorrectionDialog";
import { SUBSONIC_1HZ_CAP } from "@/dsp/subsonic";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useMicStore } from "@/store/micStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { CorrectionPanel } from "@/views/measure/CorrectionPanel";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { click, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const INITIAL_TOOLS = useToolsStore.getState();
const INITIAL_DSP = useDspStore.getState();
const tt = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);
const ingest = (m: unknown) => act(() => useToolsStore.getState().ingestServerMessage(m as never));

const FREQS = [20, 100, 1000, 20000];
const PHONE = "remote:phone:usb-1";
const LAPTOP = "{0.0.1.00000000}.laptop";

const point = (id: number, micId: string): MeasurementPointSummary => ({
  id,
  snr_db: 30,
  peak_db: -12,
  has_ir: true,
  mic_id: micId,
});

/** Mérési eredmény a megadott mikrofonú pontokkal; a `remote_mic` alapból az utolsó pontét követi (mint a motoré). */
function result(mics: string[], over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  const phoneLast = mics[mics.length - 1] === PHONE;
  return {
    type: "measurement_result",
    channel: "left",
    snr_db: 30,
    peak_db: -12,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 78,
    recommended_subsonic_hz: 55,
    point_count: mics.length,
    points: mics.map((m, i) => point(i + 1, m)),
    freqs: FREQS,
    measured_dbs: FREQS.map(() => 0),
    target_dbs: FREQS.map(() => 0),
    bands: [{ type: 1, freq: 100, gainDb: -6, q: 1 }],
    ...(phoneLast ? { remote_mic: true, remote_mic_drift_ppm: 4.5, remote_mic_path: "verified" } : {}),
    ...over,
  };
}

beforeAll(loadI18nAndRo);

let container: HTMLDivElement;
let root: Root;

beforeEach(() => {
  downloads.length = 0;
  localStorage.clear();
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  act(() => {
    useDspStore.setState(INITIAL_DSP, true);
    useToolsStore.setState(INITIAL_TOOLS, true);
  });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useSystemStore.setState({ activeModal: null });
  useDspStore.setState({ caps: ["room_analysis", "room_phase", SUBSONIC_1HZ_CAP] });
  useMicStore.getState().reset();
  resetMeasure("response");
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

const renderPanel = () =>
  act(() =>
    root.render(
      <>
        <MeasureStage />
        <CorrectionPanel t={tt} />
      </>
    )
  );

const renderDialog = () => {
  act(() => {
    useToolsStore.getState().setRoomStep(3);
    useSystemStore.setState({ activeModal: "roomCorrection" });
  });
  act(() => root.render(<RoomCorrectionDialog />));
};

describe("K27/4: telefonos mikrofonnal mért sorozat", () => {
  const cases: Array<[string, MeasurementResultMessage, boolean]> = [
    ["laptopos", result([LAPTOP, LAPTOP]), false],
    ["telefonos", result([PHONE]), true],
    ["vegyes, a telefonos pont az utolsó", result([LAPTOP, PHONE]), true],
    ["vegyes, a laptopos pont az utolsó (nincs remote_mic)", result([PHONE, LAPTOP]), true],
    ["visszatöltött telefonos (nincs remote_mic)", result([PHONE, LAPTOP], { restored: true }), true],
    ["visszatöltött laptopos", result([LAPTOP], { restored: true }), false],
    // A telefonos pont törlése utáni újraszámolás a legutóbbi mérés beállításával megy: a pontok a mérvadók
    ["a telefonos pont törölve, a remote_mic ott maradt", result([LAPTOP], { remote_mic: true, recomputed: true }), false],
  ];

  it.each(cases)("%s", (_name, msg, phone) => {
    ingest(msg);
    renderPanel();
    expect(q("meas-phone-low")?.textContent ?? null).toBe(phone ? tt("meas.phoneLowNotice") : null);
    expect(q("subsonic-rec") === null).toBe(phone);
    expect(q("btn-subsonic-rec-apply") === null).toBe(phone);
  });

  it("telefonos ellenőrző mérés laptopos sorozaton: felirat van, a javaslat marad", () => {
    ingest(result([LAPTOP], { remote_mic: true, verify: true, verify_point_count: 1 }));
    renderPanel();
    expect(q("meas-phone-low")).not.toBeNull();
    expect(q("btn-subsonic-rec-apply")).not.toBeNull();
  });

  it("a korábban alkalmazott mélyvágás visszavonása telefonos pont után is megmarad", () => {
    useDspStore.setState({ subsonicUndo: { subsonicHz: 20 } });
    ingest(result([LAPTOP, PHONE]));
    renderPanel();
    expect(q("btn-subsonic-rec-undo")).not.toBeNull();
    expect(q("btn-subsonic-rec-apply")).toBeNull();
    expect(q("subsonic-rec-text")).toBeNull();
  });

  it("a mérőablak eredményénél is kiírja", () => {
    renderDialog();
    click(q("btn-room-start-sweep"));
    ingest(result([PHONE]));
    expect(q("room-done-phone-low")?.textContent).toBe(tt("meas.phoneLowNotice"));
  });

  it("a mentett fájlban a mikrofon azonosítója nélkül is telefonos marad a vegyes sorozat", () => {
    ingest(result([PHONE, LAPTOP]));
    renderPanel();
    click(q("btn-room-adv-toggle"));
    click(q("btn-room-save-session"));
    const saved = JSON.parse(downloads[0]!) as MeasurementResultMessage;
    expect(saved.points?.some((p) => p.mic_id !== undefined)).toBe(false);
    expect(saved.remote_mic).toBe(true);
    act(() => useToolsStore.getState().loadSavedMeasurement(saved));
    expect(q("meas-phone-low")).not.toBeNull();
    expect(q("subsonic-rec")).toBeNull();
  });
});

describe("K27/2: az „Új mérési sorozat” kiírja, hány pont törlődik", () => {
  it("a pontok számával, a törlés idejéről szóló magyarázattal", () => {
    ingest(result([LAPTOP, LAPTOP, LAPTOP]));
    renderDialog();
    expect(q("room-append-choice")?.textContent).toContain(tt("meas.appendNo", { n: 3 }));
    expect(tt("meas.appendNo", { n: 3 })).toContain("3 pont törlődik");
    expect(q("room-append-no-hint")?.textContent).toBe(tt("meas.appendNoHint"));
    // A felirat csak kiírás: a választás a tárolóé marad
    const append = useToolsStore.getState().room.appendNextPoint;
    expect((q("room-append-yes") as HTMLInputElement).checked).toBe(append);
    expect((q("room-append-no") as HTMLInputElement).checked).toBe(!append);
  });
});

describe("K27/3: a zajhiba két teendője", () => {
  it("külön mondatban, elöl a hangosabb mérés", () => {
    renderDialog();
    click(q("btn-room-start-sweep"));
    ingest({ type: "measurement_error", step_id: "analysis", error: "NOISY_ROOM", message: "" });
    const text = tt("rw.errNoisy");
    expect(document.querySelector('[data-testid="dialog-room-correction"]')?.textContent).toContain(text);
    const louder = text.indexOf("Mérj nagyobb hangerővel.");
    const quieter = text.indexOf("Ha ez nem elég, csendesítsd a szobát.");
    expect(louder).toBeGreaterThan(0);
    expect(quieter).toBeGreaterThan(louder);
  });
});

describe("K27/1: tanács a brumm-jelzés alatt", () => {
  const renderHum = (hum: { hum_hz?: number; hum_effect_db?: number }) =>
    act(() => root.render(<HumResultInfo t={tt} result={hum} removeHum={false} onToggle={() => {}} />));

  it("csak akkor látszik, ha brumm van", () => {
    renderHum({ hum_hz: 50, hum_effect_db: 3 });
    expect(q("room-hum-touch")?.textContent).toBe(tt("hum.touchTest"));
    renderHum({});
    expect(q("room-hum-touch")).toBeNull();
  });
});
