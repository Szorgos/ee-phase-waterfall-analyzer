/**
 * S3 L3: a mikrofon nyers (RAW) felvételi módja és a hálózati brumm a mérődialógusban.
 * A valódi tároló (`useToolsStore`) és a valódi mérődialógus (`RoomCorrectionDialog`) fut; a motor üzenetei a
 * `measurement_session.hpp` mezői szerint (mic_raw, mic_fx, hum_hz, hum_effect_db, hum_removed, hum_rejected).
 *  - a szintpróbánál a nyers mód sora a tényleges állapotot mondja; mező nélkül nincs sor;
 *  - az eredménynél a brumm sora: kivonás csak ≥ 0,5 dB-es hatásnál kínálva; elvetett brummnál az ok;
 *  - a kapcsoló a `start_measurement` `remove_hum` mezőjét adja; nélküle az üzenet a régi; bezáráskor kikapcsol.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage } from "@/ws/protocol";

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
}));

import { RoomCorrectionDialog } from "@/components/dialogs/RoomCorrectionDialog";
import { micRawText } from "@/components/dialogs/MicHumInfo";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useMicStore } from "@/store/micStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { translate } from "@/i18n";
import { loadI18nAndRo, q } from "./measureHarness";

const ingest = (m: unknown) => act(() => useToolsStore.getState().ingestServerMessage(m as never));
const setRoom = (patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) =>
  act(() => useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } })));
const t = (k: string, v?: Record<string, string | number>) => translate("hu", k, v);

const baseResult = {
  type: "measurement_result",
  channel: "left",
  snr_db: 48,
  peak_db: -12,
  recommended_preamp_db: -3,
  speaker_low_cutoff_hz: 40,
  point_count: 1,
  points: [{ id: 1, snr_db: 48, peak_db: -12 }],
  freqs: [100, 1000, 10000],
  measured_dbs: [0, 0, 0],
  target_dbs: [0, 0, 0],
  bands: [],
};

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
  useDspStore.setState({ caps: [] });
  useMicStore.getState().reset();
  setRoom({
    step: 1,
    channel: "left",
    selectedMicId: "default",
    inputs: [],
    devicesAvailable: true,
    measureError: null,
    measureDone: null,
    result: null,
    sweepRunning: false,
    levelCheckRunning: false,
    micRaw: null,
    micFx: null,
    removeHum: false,
    appendNextPoint: false,
  });
});

afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

const renderDialog = () => {
  act(() => useSystemStore.setState({ activeModal: "roomCorrection" }));
  act(() => root.render(<RoomCorrectionDialog />));
};
const lastStart = () => [...sent].reverse().find((m) => m.type === "start_measurement") as Record<string, unknown> | undefined;

describe("S3: a mikrofon nyers felvételi módja", () => {
  it("a szintpróbánál a tényleges állapot látszik; mező nélkül nincs sor", () => {
    renderDialog();
    act(() => useToolsStore.getState().setRoomStep(2));
    ingest({ type: "mic_level", peak_db: -30 });
    expect(q("room-level-mic-raw")).toBeNull();

    ingest({ type: "mic_level", peak_db: -30, mic_raw: "active" });
    expect(q("room-level-mic-raw")!.textContent).toBe(t("micraw.active"));
    // a felirat nem állít feldolgozásmentességet
    expect(q("room-level-mic-raw")!.textContent).not.toMatch(/feldolgozás nélkül/);

    ingest({ type: "mic_level", peak_db: -30, mic_raw: "unsupported", mic_fx: "on" });
    expect(q("room-level-mic-raw")!.textContent).toBe(`${t("micraw.unsupported")} ${t("micraw.fx.on")}`);

    // a mic_fx hiányában (de nem aktív nyers módnál) „nem ismert”
    ingest({ type: "mic_level", peak_db: -30, mic_raw: "failed" });
    expect(q("room-level-mic-raw")!.textContent).toBe(`${t("micraw.failed")} ${t("micraw.fx.unknown")}`);
    expect(micRawText(t, null, null)).toBeNull();
  });
});

describe("S3: hálózati brumm az eredménynél", () => {
  it("brumm nélkül nincs sor és nincs kapcsoló, a start_measurement nem kap remove_hum mezőt", () => {
    renderDialog();
    act(() => useToolsStore.getState().setRoomStep(3));
    ingest(baseResult);
    expect(q("room-done-mic-raw")).toBeNull();
    expect(q("room-hum")).toBeNull();
    act(() => useToolsStore.getState().startMeasurement());
    expect(lastStart()).toBeDefined();
    expect("remove_hum" in lastStart()!).toBe(false);
  });

  it("≥ 0,5 dB-es hatásnál felkínálja a kivonást; a kapcsoló a remove_hum-ot adja; bezáráskor kikapcsol", () => {
    renderDialog();
    act(() => useToolsStore.getState().setRoomStep(3));
    ingest({ ...baseResult, mic_raw: "active", hum_hz: 50, hum_effect_db: 1.84, hum_removed: false, hum_rejected: false });
    expect(q("room-done-mic-raw")!.textContent).toBe(t("micraw.active"));
    expect(q("room-hum-text")!.textContent).toBe(`${t("hum.found", { hz: 50 })} ${t("hum.effect", { db: "1.8" })}`);
    const chk = q("chk-room-remove-hum") as HTMLInputElement;
    expect(chk).not.toBeNull();
    expect(chk.checked).toBe(false);
    act(() => chk.click());
    expect(useToolsStore.getState().room.removeHum).toBe(true);
    act(() => useToolsStore.getState().startMeasurement());
    expect(lastStart()!.remove_hum).toBe(true);

    // a kivont brumm: kimondja, és a kapcsoló marad (kikapcsolható)
    ingest({ ...baseResult, hum_hz: 50, hum_effect_db: 1.8, hum_removed: true, hum_rejected: false });
    expect(q("room-hum-text")!.textContent).toContain(t("hum.removed"));
    expect((q("chk-room-remove-hum") as HTMLInputElement).checked).toBe(true);

    // a mérési ablak bezárása után a kapcsoló kikapcsol (D6 = A)
    const closeBtn = document.querySelector(`button[aria-label="${t("common.close")}"]`) as HTMLButtonElement;
    expect(closeBtn).not.toBeNull();
    act(() => closeBtn.click());
    expect(useSystemStore.getState().activeModal).toBeNull();
    expect(useToolsStore.getState().room.removeHum).toBe(false);
  });

  it("0,5 dB alatti hatásnál csak tájékoztat, kapcsoló nélkül", () => {
    renderDialog();
    act(() => useToolsStore.getState().setRoomStep(3));
    ingest({ ...baseResult, hum_hz: 60, hum_effect_db: 0.16, hum_removed: false, hum_rejected: false });
    expect(q("room-hum-text")!.textContent).toBe(`${t("hum.found", { hz: 60 })} ${t("hum.small")}`);
    expect(q("chk-room-remove-hum")).toBeNull();
  });

  it("a kapu által elvetett brummnál kimondja, miért nem vonható ki, és nem kínál kivonást", () => {
    renderDialog();
    act(() => useToolsStore.getState().setRoomStep(3));
    ingest({ ...baseResult, hum_hz: 50, hum_effect_db: 2.5, hum_removed: false, hum_rejected: true });
    expect(q("room-hum-text")!.textContent).toBe(`${t("hum.found", { hz: 50 })} ${t("hum.rejected")}`);
    expect(q("chk-room-remove-hum")).toBeNull();
  });
});
