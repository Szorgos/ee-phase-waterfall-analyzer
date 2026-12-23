/**
 * roomMicMissing.test.tsx – K12: az eltűnt mikrofon nevét írjuk ki (nem a Windows hosszú azonosítóját), és a
 * mérőablak magassága rögzített, hogy egy megjelenő üzenet ne tolja el a gombokat.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

vi.mock("@/ws/session", () => ({
  sendEngineMessage: vi.fn(() => true),
  getWsSession: vi.fn().mockReturnValue(null),
}));

import { RoomCorrectionDialog } from "@/components/dialogs/RoomCorrectionDialog";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { ROOM_MIC_NAME_STORAGE_KEY, useToolsStore } from "@/store/toolsStore";
import { lastSeenMic, missingMicName } from "@/utils/remoteMic";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const MIC_ID = "{0.0.1.00000000}.{6f1c2a9e-1111-2222-3333-444455556666}";
const MIC_NAME = "Mérőmikrofon (USB Audio)";
const OTHER = { id: "{0.0.1.00000000}.{other}", name: "Beépített mikrofon", default: true };

let host: HTMLDivElement;
let root: Root;

const render = () => act(() => root.render(<RoomCorrectionDialog />));
const q = (testId: string) => document.querySelector<HTMLElement>(`[data-testid="${testId}"]`);
const room = () => useToolsStore.getState().room;
const setRoom = (patch: Partial<ReturnType<typeof room>>) =>
  act(() => useToolsStore.setState((s) => ({ room: { ...s.room, ...patch } })));
const devices = (inputs: unknown[]) =>
  act(() => useToolsStore.getState().ingestServerMessage({ type: "audio_devices", inputs, available: true } as never));

describe("eltűnt mikrofon (K12)", () => {
  beforeEach(() => {
    localStorage.clear();
    // szótár nélkül a `translate` a kulcsot adja vissza; a nevet behelyettesítő mondatokhoz kell a sablon
    window.AQ_I18N = {
      hu: { "meas.step3Summary": "Mikrofon: {mic} · {cal}", "rw.micUnavailableWarn": "Nem elérhető: {name}" },
    };
    useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
    useSystemStore.setState({ activeModal: "roomCorrection" });
    useToolsStore.setState((s) => ({
      room: { ...s.room, step: 1, inputs: [], selectedMicId: "default", micLastSeen: null, micAgcWarning: false },
    }));
    host = document.createElement("div");
    document.body.appendChild(host);
    root = createRoot(host);
  });

  afterEach(() => {
    act(() => root.unmount());
    host.remove();
    useSystemStore.setState({ activeModal: null });
  });

  it("a kiválasztáskor megjegyzett nevet írja ki, az azonosítót sehol", () => {
    devices([OTHER, { id: MIC_ID, name: MIC_NAME }]);
    act(() => useToolsStore.getState().selectRoomMic(MIC_ID));
    expect(JSON.parse(localStorage.getItem(ROOM_MIC_NAME_STORAGE_KEY) ?? "null")).toEqual({ id: MIC_ID, name: MIC_NAME });
    devices([OTHER]); // kihúzták
    render();
    const select = q("room-mic-select") as HTMLSelectElement;
    expect(select.value).toBe(MIC_ID);
    expect(select.selectedOptions[0]!.textContent).toContain(MIC_NAME);
    expect(q("dialog-room-correction")!.textContent).not.toContain(MIC_ID);
    expect(q("dialog-room-correction")!.textContent).toContain(`Nem elérhető: ${MIC_NAME}`);
    setRoom({ step: 3 });
    expect(q("room-step3-summary")!.textContent).toContain(MIC_NAME);
    expect(q("room-step3-summary")!.textContent).not.toContain(MIC_ID);
  });

  it("a korábban (név nélkül) tárolt választás nevét az első listából megjegyzi", () => {
    setRoom({ selectedMicId: MIC_ID });
    devices([OTHER, { id: MIC_ID, name: MIC_NAME }]);
    expect(room().micLastSeen).toEqual({ id: MIC_ID, name: MIC_NAME });
  });

  it("ismeretlen névnél „Korábban választott mikrofon”, nem az azonosító", () => {
    setRoom({ selectedMicId: MIC_ID });
    devices([OTHER]);
    render();
    const select = q("room-mic-select") as HTMLSelectElement;
    expect(select.selectedOptions[0]!.textContent).toContain("rw.micPrevious");
    expect(q("dialog-room-correction")!.textContent).toContain("rw.micUnavailableWarnUnnamed");
    expect(q("dialog-room-correction")!.textContent).not.toContain(MIC_ID);
  });

  it("az átnevezett név elsőbbséget kap, az azonosítóval egyező név nem számít névnek", () => {
    const seen = { id: MIC_ID, name: MIC_NAME };
    expect(missingMicName(MIC_ID, seen, { [`pc:${MIC_ID}`]: "Saját mikrofon" }, "hu")).toBe("Saját mikrofon");
    expect(missingMicName(MIC_ID, { ...seen, id: "más" }, {}, "hu")).toBeNull();
    expect(missingMicName(MIC_ID, { ...seen, name_en: "Measurement mic" }, {}, "en")).toBe("Measurement mic");
    expect(lastSeenMic({ id: MIC_ID, name: MIC_ID })).toBeNull();
  });

  it("a szintpróba üzenete a gomb után jelenik meg, és az ablak magassága nem a tartalomtól függ", () => {
    setRoom({ step: 2 });
    render();
    const popup = q("dialog-room-correction")!;
    // rögzített magasság: a középre igazított ablak nem nő, nem csúszik el
    expect(popup.className).toMatch(/(^|\s)h-\[/);
    const button = q("btn-room-level-check")!;
    const card = button.closest('[data-testid="room-step-2"]')!;
    const before = Array.from(card.querySelectorAll("*")).indexOf(button);
    setRoom({ micAgcWarning: true });
    const alert = card.querySelector('[role="alert"]')!;
    expect(alert.textContent).toContain("rw.agcWarning");
    expect(Array.from(card.querySelectorAll("*")).indexOf(button)).toBe(before);
    expect(button.compareDocumentPosition(alert) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
  });
});
