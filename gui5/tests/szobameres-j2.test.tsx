/**
 * J2: Windowsos „A kiválasztott mikrofon nem található” hiba – a felület oldala.
 * A valódi tároló (`useToolsStore`) és a valódi mérődialógus (`RoomCorrectionDialog`) fut valódi motorüzenetekkel:
 *  - a `MIC_timeout` és a `MIC_backend` saját, lefordított szöveget kap (nem az általános „Mérési hiba (KÓD)”-ot);
 *  - minden `MIC_*` hiba után kimegy a `list_audio_devices` (a mikrofonlista frissítése), más hibánál nem;
 *  - a mérés elején, az első `measurement_progress` előtt „Mikrofon indítása…” látszik;
 *  - mikrofonhibánál a dialógus a frissített listából választást kér, és magától nem vált másik mikrofonra.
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
  switchToClassicUi: () => {},
}));

import { RoomCorrectionDialog, roomMeasureErrorText } from "@/components/dialogs/RoomCorrectionDialog";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { choose, loadI18nAndRo, q } from "./measureHarness";

function setRoom(patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) {
  useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } }));
}

const ingest = (m: unknown) => act(() => useToolsStore.getState().ingestServerMessage(m as never));
const listRequests = () => sent.filter((m) => m.type === "list_audio_devices").length;
const micError = (error: string) => ({
  type: "measurement_error",
  step_id: "microphone",
  error,
  message: "A mikrofon nem indult el időben.",
});

beforeAll(loadI18nAndRo);

let container: HTMLDivElement;
let root: Root;

beforeEach(() => {
  sent.length = 0;
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useSystemStore.setState({ activeModal: null });
  setRoom({
    step: 3,
    channel: "left",
    selectedMicId: "default",
    inputs: [{ id: "{0.0.1}.{webcam}", name: "Webkamera mikrofon", default: false }],
    devicesAvailable: true,
    measureError: null,
    measureDone: null,
    sweepRunning: false,
    sweepProgress: 0,
    sweepStepId: "",
    levelCheckRunning: false,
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

describe("J2: mikrofonhiba-feliratok", () => {
  it("MIC_timeout és MIC_backend saját szöveget kap magyarul és angolul", () => {
    const huTimeout = roomMeasureErrorText("hu", "MIC_timeout");
    expect(huTimeout).toBe(
      "A mikrofon nem indult el időben (10 s). Próbáld újra; ha most dugtad be, várj néhány másodpercet."
    );
    expect(roomMeasureErrorText("en", "MIC_timeout")).toContain("did not start in time (10 s)");
    expect(roomMeasureErrorText("hu", "MIC_backend")).toBe(
      "A mikrofon nem indítható (rendszerhiba). Próbáld újra, vagy válassz másik mikrofont."
    );
    // nem az általános „Mérési hiba (KÓD)” szöveg
    expect(huTimeout).not.toContain("Mérési hiba");
    expect(roomMeasureErrorText("hu", "MIC_backend")).not.toContain("MIC_backend");
    // a meglévő kódok változatlanok, ismeretlen kódnál marad az általános szöveg
    expect(roomMeasureErrorText("hu", "MIC_no_device")).toBe("A kiválasztott mikrofon nem található – válassz másikat.");
    expect(roomMeasureErrorText("hu", "MIC_valami_uj")).toBe("Mérési hiba (MIC_valami_uj).");
  });
});

describe("J2: mikrofonlista frissítése hiba után", () => {
  it("minden MIC_* hiba után kimegy a list_audio_devices, más hibánál nem", () => {
    ingest({ type: "measurement_started" });
    ingest(micError("MIC_timeout"));
    expect(listRequests()).toBe(1);
    const room = useToolsStore.getState().room;
    expect(room.measureError).toBe("MIC_timeout");
    expect(room.sweepRunning).toBe(false);

    for (const code of ["MIC_no_device", "MIC_busy", "MIC_permission", "MIC_format", "MIC_backend", "MIC_STOPPED"]) {
      ingest(micError(code));
    }
    expect(listRequests()).toBe(7);

    sent.length = 0;
    ingest({ type: "measurement_error", step_id: "analysis", error: "NO_SIGNAL", message: "x" });
    ingest({ type: "measurement_error", step_id: "measuring", error: "BUSY", message: "x" });
    expect(listRequests()).toBe(0);
  });
});

describe("J2: a mérődialógus", () => {
  it("indításkor „Mikrofon indítása…”, az első lejátszási üzenet után a lejátszás felirata", () => {
    renderDialog();
    ingest({ type: "measurement_started", channel: "left", level_db: -20 });
    expect(q("room-sweep-status")!.textContent).toContain("Mikrofon indítása…");
    ingest({ type: "measurement_progress", step_id: "sweep_playback", progress: 0.1 });
    expect(q("room-sweep-status")!.textContent).toContain("Mérőjel lejátszása és felvétele…");
    expect(document.body.textContent).not.toContain("mic_start");
  });

  it("MIC_timeout után a felirat, a frissített lista és választáskérés; magától nem vált mikrofont", () => {
    renderDialog();
    ingest({ type: "measurement_started", channel: "left", level_db: -20 });
    ingest(micError("MIC_timeout"));

    const alert = q("room-step-3")!.querySelector('[role="alert"]')!;
    expect(alert.textContent).toContain("A mikrofon nem indult el időben (10 s).");
    expect(q("room-mic-retry")?.textContent).toContain("Válaszd ki a mikrofont, majd próbáld újra:");
    expect(listRequests()).toBe(1);

    // A motor válasza a lekérésre: a frissen bedugott USB-mikrofon is megjelenik a választóban
    ingest({
      type: "audio_devices",
      available: true,
      inputs: [
        { id: "{0.0.1}.{webcam}", name: "Webkamera mikrofon", default: false },
        { id: "{0.0.1}.{usb}", name: "USB mérőmikrofon", default: true },
      ],
    });
    const select = q("room-mic-retry-select") as HTMLSelectElement;
    const options = [...select.options].map((o) => o.textContent);
    expect(options).toEqual(["Alapértelmezett mikrofon", "Webkamera mikrofon", "USB mérőmikrofon"]);
    // nincs automatikus tartalék: a kiválasztás marad, amíg a felhasználó nem dönt
    expect(useToolsStore.getState().room.selectedMicId).toBe("default");
    expect(select.value).toBe("default");

    choose(select, "{0.0.1}.{usb}");
    expect(useToolsStore.getState().room.selectedMicId).toBe("{0.0.1}.{usb}");
    // a választás nem indít mérést magától
    expect(sent.some((m) => m.type === "start_measurement")).toBe(false);
  });

  it("nem mikrofonhibánál (pl. NO_SIGNAL, MIC_TOO_QUIET) nincs választó", () => {
    renderDialog();
    ingest({ type: "measurement_error", step_id: "analysis", error: "NO_SIGNAL", message: "x" });
    expect(q("room-step-3")!.querySelector('[role="alert"]')).not.toBeNull();
    expect(q("room-mic-retry")).toBeNull();
    ingest({ type: "measurement_error", step_id: "analysis", error: "MIC_TOO_QUIET", message: "x" });
    expect(q("room-mic-retry")).toBeNull();
  });

  it("a szintpróba (2. lépés) mikrofonhibájánál is van választó", () => {
    setRoom({ step: 2 });
    renderDialog();
    ingest({ type: "level_check_started" });
    ingest(micError("MIC_no_device"));
    expect(q("room-mic-retry")).not.toBeNull();
    expect(listRequests()).toBe(1);
  });
});
