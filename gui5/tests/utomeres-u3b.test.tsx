/**
 * U3b: a mérő párbeszédablak ellenőrző módja és a belépés a „Szobakorrekció (EQ)” részből.
 * A valódi `RoomCorrectionDialog`, `CorrectionPanel` és tárolók futnak; a motor üzenetei a `measurement_session.hpp`
 * alakját követik (verify_* mezők), a küldött üzeneteket az elkapott `sendEngineMessage` mutatja.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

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

import { RoomCorrectionDialog, verifyRaisedLevelDb } from "@/components/dialogs/RoomCorrectionDialog";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useMicStore } from "@/store/micStore";
import { useSystemStore } from "@/store/systemStore";
import { ROOM_VERIFY_CAP, useToolsStore } from "@/store/toolsStore";
import { CorrectionPanel } from "@/views/measure/CorrectionPanel";
import { click, loadI18nAndRo, q } from "./measureHarness";

const INITIAL_TOOLS = useToolsStore.getState();
const ingest = (m: unknown) => act(() => useToolsStore.getState().ingestServerMessage(m as never));
const setRoom = (patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) =>
  act(() => useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } })));
const starts = () =>
  sent.filter((m) => m.type === "start_measurement") as Array<Record<string, unknown> & { type: "start_measurement" }>;
const tt = (key: string, vars?: Record<string, string | number>) => translate("hu", key, vars);

const FREQS = [20, 100, 1000, 20000];

/** Két helyes, bal csatornás nyers mérés (a motor eredménye). */
function rawResult(over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  return {
    type: "measurement_result",
    channel: "left",
    snr_db: 50,
    peak_db: -12,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 40,
    point_count: 2,
    points: [
      { id: 1, snr_db: 50, peak_db: -12, has_ir: true },
      { id: 2, snr_db: 49, peak_db: -12, has_ir: true },
    ],
    freqs: FREQS,
    measured_dbs: FREQS.map(() => 0),
    target_dbs: FREQS.map(() => 0),
    bands: [{ type: 1, freq: 100, gainDb: -6, q: 1 }],
    ...over,
  };
}

/** Friss ellenőrző eredmény `n` ellenőrző ponttal (az utolsó azonosítója 10 + n). */
function verifyResult(n: number, over: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  return rawResult({
    recomputed: true,
    verify: true,
    verify_point_count: n,
    verify_points: Array.from({ length: n }, (_, i) => ({ id: 11 + i, snr_db: 44.5, peak_db: -14 })),
    verify_measured_dbs: FREQS.map(() => 0.5),
    verify_snr_db: 44.5,
    verify_snr_drop_db: 0.5,
    verify_preamp_db: -1,
    verify_low_snr: false,
    ...over,
  });
}

beforeAll(loadI18nAndRo);

let container: HTMLDivElement;
let root: Root;

beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useSystemStore.setState({ activeModal: null });
  useDspStore.setState((s) => ({
    caps: ["room_analysis", "room_phase", ROOM_VERIFY_CAP],
    modules: { ...s.modules, eq: true },
  }));
  useMicStore.getState().reset();
  act(() => useToolsStore.setState(INITIAL_TOOLS, true));
  setRoom({ channel: "both", levelDb: -20, selectedMicId: "default", inputs: [], devicesAvailable: true, cal: null });
  // A nyers mérés (bal csatorna, 2 hely) már megvan
  ingest(rawResult());
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

const renderDialog = () => {
  act(() => useSystemStore.setState({ activeModal: "roomCorrection" }));
  act(() => root.render(<RoomCorrectionDialog />));
};
const enterVerify = () => act(() => useToolsStore.getState().setRoomVerifyMode(true));

describe("U3b: ellenőrző mód a párbeszédablak 3. lépésében", () => {
  it("fejléc, magyarázat, a csatorna a nyers mérésé, és verify: true + append: false megy ki", () => {
    enterVerify();
    renderDialog();
    expect(q("room-dialog-title")?.textContent).toBe(tt("verify.dialogTitle"));
    expect(q("room-verify-intro")?.textContent).toBe(tt("verify.intro"));
    expect(q("room-verify-place")?.textContent).toBe(tt("verify.placePrompt", { no: 1, n: 2 }));
    click(q("btn-room-start-sweep"));
    const s = starts();
    expect(s).toHaveLength(1);
    expect(s[0]!.verify).toBe(true);
    expect(s[0]!.append).toBe(false);
    // A nyers mérés bal csatornás volt: a tároló „both”-ja helyett „left” megy (különben channel_mismatch)
    expect(s[0]!.channel).toBe("left");
  });

  it("a második hely a körhöz adódik (append: true), a sorszám a motor ellenőrző pontjaiból jön", () => {
    enterVerify();
    renderDialog();
    click(q("btn-room-start-sweep"));
    ingest(verifyResult(1));
    expect(q("room-verify-done")?.textContent).toContain(tt("verify.doneLine", { no: 1, n: 2, snr: "44.5" }));
    click(q("btn-room-verify-next"));
    expect(q("room-verify-place")?.textContent).toBe(tt("verify.placePrompt", { no: 2, n: 2 }));
    // A hozzáfűzés/új sorozat választó a sorozaton belül nem jelenik meg
    expect(q("room-append-choice")).toBeNull();
    click(q("btn-room-start-sweep"));
    const s = starts();
    expect(s).toHaveLength(2);
    expect(s[1]!.verify).toBe(true);
    expect(s[1]!.append).toBe(true);
    expect(s[1]!.channel).toBe("left");
  });

  it("a nyers pontok számán túli hely más szöveget kap (nem állítja, hogy ott nyers mérés volt)", () => {
    enterVerify();
    renderDialog();
    ingest(verifyResult(2));
    click(q("btn-room-verify-next"));
    expect(q("room-verify-place")?.textContent).toBe(tt("verify.placePromptExtra", { no: 3, n: 2 }));
  });

  it("a harmadik választó csak room_verify cappel jelenik meg, és ellenőrző módba vált", () => {
    act(() => useToolsStore.getState().setRoomStep(3));
    renderDialog();
    expect(q("room-append-verify")).not.toBeNull();
    click(q("room-append-verify"));
    expect(useToolsStore.getState().room.verifyMode).toBe(true);
    expect(useToolsStore.getState().room.channel).toBe("left");
    expect(q("room-dialog-title")?.textContent).toBe(tt("verify.dialogTitle"));
    // vissza a nyers módba
    click(q("room-append-no"));
    expect(useToolsStore.getState().room.verifyMode).toBe(false);

    act(() => useDspStore.setState({ caps: ["room_analysis", "room_phase"] }));
    expect(q("room-append-verify")).toBeNull();
  });

  it("az „Új sorozat” magyarázata kimondja, hogy az ellenőrző mérések is törlődnek (ha vannak)", () => {
    act(() => useToolsStore.getState().setRoomStep(3));
    renderDialog();
    expect(q("room-append-no-hint")?.textContent).toBe(tt("meas.appendNoHint"));
    ingest(verifyResult(1, { verify: undefined }));
    expect(q("room-append-no-hint")?.textContent).toBe(`${tt("meas.appendNoHint")} ${tt("verify.newSeriesHint")}`);
  });

  it("más mikrofonnál, mint a nyers mérésnél, figyelmeztet (nem tilt)", () => {
    setRoom({ rawMeasureMic: { micId: "alsa_input.umik", calKey: null } });
    enterVerify();
    renderDialog();
    expect(q("room-verify-mic-mismatch")?.textContent).toBe(tt("verify.micMismatch"));
    expect((q("btn-room-start-sweep") as HTMLButtonElement).disabled).toBe(false);
    setRoom({ rawMeasureMic: { micId: "default", calKey: null } });
    expect(q("room-verify-mic-mismatch")).toBeNull();
  });

  it("NO_POINTS: szöveg és „Nyers mérés indítása” gomb, ami nyers, új sorozatot indít", () => {
    enterVerify();
    renderDialog();
    ingest({ type: "measurement_error", error: "NO_POINTS", step_id: "verify" });
    expect(q("room-measure-error")?.textContent).toBe(tt("verify.errNoPoints"));
    click(q("btn-room-verify-start-raw"));
    const s = starts();
    expect(s).toHaveLength(1);
    expect("verify" in s[0]!).toBe(false);
    expect(s[0]!.append).toBe(false);
    expect(useToolsStore.getState().room.verifyMode).toBe(false);
  });

  it("gyenge jel: figyelmeztetés a motor számaival és szintemelő gomb (−20 + 6 → −14 dBFS), kézi indítással", () => {
    enterVerify();
    renderDialog();
    click(q("btn-room-start-sweep"));
    ingest(verifyResult(1, { verify_low_snr: true, verify_preamp_db: -6, verify_snr_drop_db: 6.7 }));
    expect(q("room-verify-low-snr")?.textContent).toContain(tt("verify.lowSnr", { pre: "-6.0", drop: "6.7" }));
    const btn = q("btn-room-verify-louder");
    expect(btn?.textContent).toBe(tt("verify.retryLouder", { level: -14 }));
    sent.length = 0;
    click(btn);
    const r = useToolsStore.getState().room;
    expect(r.levelDb).toBe(-14);
    // Az első hely újramérése új kört kezd (a motor a kör pontját cseréli); magától nem indul mérés
    expect(r.verifyMode).toBe(true);
    expect(r.appendNextPoint).toBe(false);
    expect(starts()).toHaveLength(0);
  });

  it("gyenge jel a 2. helyen: a gyenge pont törlődik, és az újramérés a körhöz adódik", () => {
    enterVerify();
    renderDialog();
    ingest(verifyResult(2, { verify_low_snr: true, verify_preamp_db: -8, verify_snr_drop_db: 8 }));
    sent.length = 0;
    click(q("btn-room-verify-louder"));
    const del = sent.find((m) => m.type === "measurement_delete_point") as Record<string, unknown> | undefined;
    expect(del?.point_id).toBe(12);
    expect(useToolsStore.getState().room.levelDb).toBe(-12);
    // A törlés után a motor újraszámolt eredménye nem állítja vissza a hozzáfűzést
    ingest(verifyResult(1, { verify: undefined }));
    expect(useToolsStore.getState().room.appendNextPoint).toBe(true);
    click(q("btn-room-start-sweep"));
    const all = starts();
    expect(all[all.length - 1]!.append).toBe(true);
  });

  it("a szintemelés a szintcsúszka felső határáig (−6 dBFS) megy, előerősítés nélkül nem emel", () => {
    expect(verifyRaisedLevelDb(-20, -6)).toBe(-14);
    expect(verifyRaisedLevelDb(-10, -8)).toBe(-6);
    expect(verifyRaisedLevelDb(-20, undefined)).toBe(-20);
    expect(verifyRaisedLevelDb(-20, 2)).toBe(-20);
  });

  it("vészleállítás ellenőrző mérés közben: „új pont nem került be”", () => {
    enterVerify();
    renderDialog();
    click(q("btn-room-start-sweep"));
    ingest({ type: "measurement_started", verify: true });
    click(q("btn-room-emergency-stop"));
    ingest({ type: "measurement_stopped" });
    expect(q("room-verify-stopped")?.textContent).toBe(tt("verify.stopped"));
  });

  it("cap nélkül (régi motor) a mérőgomb tiltott, a mérés nem indul", () => {
    enterVerify();
    act(() => useDspStore.setState({ caps: ["room_analysis"] }));
    renderDialog();
    expect((q("btn-room-start-sweep") as HTMLButtonElement).disabled).toBe(true);
  });
});

describe("U3b: belépés a „Szobakorrekció (EQ)” részből", () => {
  const renderPanel = () => act(() => root.render(<CorrectionPanel t={tt as never} />));

  it("„Ellenőrző mérés…” gomb: a párbeszédablak ellenőrző módban nyílik", () => {
    renderPanel();
    expect(q("room-verify-not-applied")?.textContent).toBe(tt("verify.notApplied"));
    click(q("btn-room-verify-open"));
    expect(useSystemStore.getState().activeModal).toBe("roomCorrection");
    const r = useToolsStore.getState().room;
    expect(r.verifyMode).toBe(true);
    expect(r.step).toBe(3);
    expect(r.appendNextPoint).toBe(false);
  });

  it("kikapcsolt EQ-nál ezt mondja; alkalmazás után nincs figyelmeztető sor", () => {
    act(() => useDspStore.setState((s) => ({ modules: { ...s.modules, eq: false } })));
    renderPanel();
    expect(q("room-verify-eq-off")?.textContent).toBe(tt("verify.eqOff"));
    act(() => useDspStore.setState((s) => ({ modules: { ...s.modules, eq: true } })));
    setRoom({ applied: true });
    expect(q("room-verify-eq-off")).toBeNull();
    expect(q("room-verify-not-applied")).toBeNull();
    expect(q("btn-room-verify-open")).not.toBeNull();
  });

  it("room_verify nélkül nincs gomb, csak a magyarázó sor", () => {
    act(() => useDspStore.setState({ caps: ["room_analysis", "room_phase"] }));
    renderPanel();
    expect(q("btn-room-verify-open")).toBeNull();
    expect(q("room-verify-unsupported")?.textContent).toBe(tt("verify.errUnsupported"));
  });

  it("a nyers mérés belépése (eszköztár: prepareNextPoint) kikapcsolja az ellenőrző módot", () => {
    enterVerify();
    act(() => useToolsStore.getState().prepareNextPoint());
    expect(useToolsStore.getState().room.verifyMode).toBe(false);
  });
});
