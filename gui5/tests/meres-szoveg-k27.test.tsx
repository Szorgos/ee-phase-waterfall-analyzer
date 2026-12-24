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
const sent: Array<{ type: string }> = [];
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (m: { type: string }) => {
    sent.push(m);
    return true;
  },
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
import { RoomListenBar } from "@/views/measure/ResultPage";
import { VerifyPanel } from "@/views/measure/VerifyPanel";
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
  sent.length = 0;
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
        <RoomListenBar t={tt} />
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
  // K30: a felirat csak telefonos sorozatnál, illetve vegyesnél (itt a telefonos pont törlésével újra van korrekció)
  const cases: Array<[string, MeasurementResultMessage, string | null]> = [
    ["laptopos", result([LAPTOP, LAPTOP]), null],
    ["telefonos", result([PHONE]), "meas.phoneLowNotice"],
    ["vegyes, a telefonos pont az utolsó", result([LAPTOP, PHONE]), "meas.phoneMixedNotice"],
    ["vegyes, a laptopos pont az utolsó (nincs remote_mic)", result([PHONE, LAPTOP]), "meas.phoneMixedNotice"],
    ["visszatöltött telefonos (nincs remote_mic)", result([PHONE], { remote_mic: undefined, restored: true }), "meas.phoneLowNotice"],
    ["visszatöltött laptopos", result([LAPTOP], { restored: true }), null],
    // A telefonos pont törlése utáni újraszámolás a legutóbbi mérés beállításával megy: a pontok a mérvadók
    ["a telefonos pont törölve, a remote_mic ott maradt", result([LAPTOP], { remote_mic: true, recomputed: true }), null],
  ];

  it.each(cases)("%s", (_name, msg, key) => {
    ingest(msg);
    renderPanel();
    const phone = key !== null;
    expect(q("meas-phone-low")?.textContent ?? null).toBe(key ? tt(key) : null);
    expect(q("subsonic-rec") === null).toBe(phone);
    expect(q("btn-subsonic-rec-apply") === null).toBe(phone);
    // A gomb tiltott, és ugyanaz az ok áll mellette; a javasolt szűrők listája nem látszik
    expect((q("btn-room-apply") as HTMLButtonElement).disabled).toBe(phone);
    expect(q("room-apply-help")?.textContent).toBe(tt(key ?? "rw.applyHelp"));
    expect(q("room-filters") === null).toBe(phone);
    // A tároló sem küld korrekciót, akárhonnan hívják
    act(() => useToolsStore.getState().applyRoomCorrection(-3));
    expect(sent.some((m) => m.type === "apply_measurement")).toBe(!phone);
  });

  it("a felirat kimondja, hogy kísérleti és nem készül belőle korrekció", () => {
    for (const key of ["meas.phoneLowNotice", "meas.phoneMixedNotice"]) {
      expect(tt(key)).toContain("kísérleti, csak tájékoztató");
      expect(tt(key).toLowerCase()).toContain("korrekció nem készül belőle");
      expect(translate("en", key).toLowerCase()).toContain("no correction is made from it");
    }
    expect(tt("meas.phoneMixedNotice")).toContain("A telefonos pontok törlése után a korrekció újra elérhető");
  });

  it("a motor rövid mondata nem ismétlődik a felirat mellett", () => {
    const hu = "A mérés elkészült (jel-zaj viszony: 30 dB).\n• A telefonos mérés kísérleti, csak tájékoztató: korrekció nem készül belőle.\n• Bal–jobb összevetés: a két hangszóró hangja egyszerre érkezik.";
    ingest(result([PHONE], { bands: [], human_summary_hu: hu }));
    renderPanel();
    const text = q("meas-summary")?.textContent ?? "";
    expect(text.split("telefonos mérés kísérleti")).toHaveLength(2);
    expect(text).toContain("Bal–jobb összevetés");
  });

  it("a telefonos pont törlése után a motor javaslata újra alkalmazható", () => {
    ingest(result([LAPTOP, PHONE], { bands: [], recommended_preamp_db: 0 }));
    renderPanel();
    expect((q("btn-room-apply") as HTMLButtonElement).disabled).toBe(true);
    ingest(result([LAPTOP], { recomputed: true }));
    expect((q("btn-room-apply") as HTMLButtonElement).disabled).toBe(false);
    click(q("btn-room-apply"));
    const m = sent.find((x) => x.type === "apply_measurement") as unknown as { bands: unknown[] };
    expect(m.bands).toHaveLength(1);
  });

  it("a már élő korrekció telefonos pont után is visszavonható, profilként nem menthető", () => {
    ingest(result([LAPTOP]));
    renderPanel();
    click(q("btn-room-apply"));
    expect((q("btn-room-undo") as HTMLButtonElement).disabled).toBe(false);
    ingest(result([LAPTOP, PHONE], { bands: [] }));
    expect((q("btn-room-undo") as HTMLButtonElement).disabled).toBe(false);
    // G4-1b: az eredeti / korrigált váltás az Eredmény oldal „Hallgasd meg” sávjába került; a panelen már nincs
    expect(q("btn-room-ab")).toBeNull();
    expect((q("btn-res-listen-original") as HTMLButtonElement).disabled).toBe(false);
    expect((q("btn-res-listen-corrected") as HTMLButtonElement).disabled).toBe(false);
    click(q("btn-res-listen-original"));
    expect(useToolsStore.getState().room.abOriginal).toBe(true);
    expect(q("btn-res-listen-original")!.textContent).toBe(tt("res.listen.original"));
    click(q("btn-res-listen-corrected"));
    expect(useToolsStore.getState().room.abOriginal).toBe(false);
    expect((q("btn-room-save-profile") as HTMLButtonElement).disabled).toBe(true);
  });

  const REFINE = {
    verify_point_count: 1,
    verify_points: [{ id: 9, snr_db: 30, peak_db: -12 }],
    verify_measured_dbs: FREQS.map(() => 0),
    verify_round: 1,
    refine_max_rounds: 3,
    refine_round: 2,
    refine_bands: [{ type: 1, freq: 100, gainDb: -4, q: 1, mode: 0, slope: 0, width: 4 }],
    refine_preamp_db: 0,
  } as Partial<MeasurementResultMessage>;
  // A motor a telefonos körhöz nem számol eltérést, és finomítás nélkül áll le
  const STOPPED: Partial<MeasurementResultMessage> = { ...REFINE, refine_round: undefined, refine_bands: undefined, refine_stop_reason: "nothing_to_refine" };

  it.each([
    ["friss telefonos ellenőrzés (régebbi motor javaslatával is)", { ...REFINE, remote_mic: true, verify: true, verify_residual_rms_db: 2 }, true],
    ["friss telefonos ellenőrzés", { ...STOPPED, remote_mic: true, verify: true }, true],
    ["újraszámolva, remote_mic nélkül", { ...STOPPED, recomputed: true }, true],
    ["helyi ellenőrzés", { ...REFINE, verify: true, verify_residual_rms_db: 2, verify_before_residual_rms_db: 3 }, false],
    ["helyi ellenőrzés, a remote_mic ott maradt", { ...REFINE, remote_mic: true, recomputed: true, verify_residual_rms_db: 2 }, false],
  ] as Array<[string, Partial<MeasurementResultMessage>, boolean]>)("finomítás: %s", (_name, over, phone) => {
    ingest(result([LAPTOP], over));
    act(() => {
      useToolsStore.setState((p) => ({ room: { ...p.room, verifyChannel: "left" } }));
      root.render(
        <>
          <MeasureStage />
          <CorrectionPanel t={tt} />
          <VerifyPanel t={tt} />
        </>
      );
    });
    expect(q("meas-phone-low")?.textContent ?? null).toBe(phone ? tt("meas.phoneVerifyNotice") : null);
    expect(q("verify-phone")?.textContent ?? null).toBe(phone ? tt("meas.phoneVerifyNotice") : null);
    expect(q("btn-verify-apply") === null).toBe(phone);
    expect(q("verify-rms") === null).toBe(phone);
    expect(q("verify-bands") === null || !phone).toBe(true);
    expect(q("verify-stop")).toBeNull();
    let applied = false;
    act(() => {
      applied = useToolsStore.getState().applyRoomRefine();
    });
    expect(applied).toBe(!phone);
    // A nyers (helyi) mérés korrekciója nem függ az ellenőrzés mikrofonjától
    expect((q("btn-room-apply") as HTMLButtonElement).disabled).toBe(false);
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
    expect((q("btn-room-apply") as HTMLButtonElement).disabled).toBe(true);
  });

  it("a korábban mentett telefonos mérés fájljából a javaslat és a „Javaslat:” sor kimarad", () => {
    renderDialog();
    act(() =>
      useToolsStore.getState().loadSavedMeasurement(
        result([], {
          points: [{ id: 1, snr_db: 30, peak_db: -12 }] as MeasurementPointSummary[],
          remote_mic: true,
          human_summary_hu: "A mérés elkészült.\n• Javaslat: a 60 Hz körüli szobai kiemelés csökkentése 6.0 dB-lel.",
        })
      )
    );
    renderPanel();
    const saved = useToolsStore.getState().room.result!;
    expect(saved.bands).toEqual([]);
    expect(saved.recommended_preamp_db).toBe(0);
    expect(saved.measured_dbs).toHaveLength(FREQS.length);
    expect(q("meas-summary")?.textContent).not.toContain("Javaslat");
    expect((q("btn-room-apply") as HTMLButtonElement).disabled).toBe(true);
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
