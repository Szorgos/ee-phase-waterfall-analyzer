/**
 * Az ablak bezáró gombja a felület oldalán: a kérdés bármilyen elvetése „cancel”-t küld az ablaknak, a jelzés csak a
 * látható kérdésről megy, és ha a motor nem fut, az ablak kérdés nélkül zár.
 * A valódi munkamenet, store és párbeszédablakok futnak; csak a WebSocket és a natív ablak hídja ál.
 */
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { CloseDialog } from "@/components/dialogs/CloseDialog";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { CLOSE_WAIT_MS } from "@/ws/closeFlow";
import type { ServerMessage } from "@/ws/protocol";
import { startEngineSession } from "@/ws/session";
import { useDspStore } from "@/store/dspStore";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

/** Soha nem kapcsolódik: a motor nem érhető el. */
class DeadSocket {
  readyState = 0;
  close() {}
  send() {}
  addEventListener() {}
  removeEventListener() {}
}

let container: HTMLDivElement;
let root: Root;
let stop: () => void;
let answers: string[];
let acks: number;

const wait = (ms: number) => act(async () => { await new Promise((r) => setTimeout(r, ms)); });
/** A bezáró gomb, ahogy az ablak kérdez (include/aq_window_close.hpp) */
const pressClose = async (engine?: boolean | "exiting") => {
  await act(async () => window.aqRequestClose!(engine));
  await wait(0);
};
const question = () => document.querySelector<HTMLElement>('[data-testid="dialog-close"]');
const confirmQuit = () => document.querySelector<HTMLElement>('[role="alertdialog"]');
const click = async (el: Element | null | undefined) => {
  expect(el).toBeTruthy();
  await act(async () => (el as HTMLElement).click());
  await wait(0);
};
const escape = async () => {
  await act(async () => {
    (document.activeElement ?? document.body).dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true, cancelable: true }));
  });
  await wait(0);
};
const pressOutside = async () => {
  await act(async () => {
    const back = document.querySelector(".aq-dialog-backdrop")!;
    for (const type of ["pointerdown", "mousedown", "pointerup", "mouseup", "click"])
      back.dispatchEvent(new MouseEvent(type, { bubbles: true, cancelable: true }));
  });
  await wait(0);
};
const ingest = (m: Record<string, unknown>) => useSystemStore.getState().ingestServerMessage(m as unknown as ServerMessage);

beforeEach(async () => {
  vi.stubGlobal("WebSocket", DeadSocket);
  localStorage.clear();
  answers = [];
  acks = 0;
  window.aetherCloseWindow = (a) => void answers.push(String(a));
  window.aetherCloseAck = () => void acks++;
  useSystemStore.setState({ activeModal: null, closePref: "ask", pairRequest: null });
  stop = startEngineSession();
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  await act(async () => root.render(<CloseDialog />));
});

afterEach(async () => {
  await act(async () => {
    useSystemStore.setState({ activeModal: null });
    root.unmount();
  });
  stop();
  container.remove();
  delete window.aetherCloseWindow;
  delete window.aetherCloseAck;
  vi.unstubAllGlobals();
});

describe("a bezárás-kérdés elvetése", () => {
  const ways: Array<[string, () => Promise<void>]> = [
    ["X gomb", () => click(question()!.querySelector("button"))],
    ["Esc", escape],
    ["kattintás a háttérre", pressOutside],
    ["másik ablak nyílik a helyén", () => act(async () => useSystemStore.getState().openModal("help"))],
    ["párosítási kérés érkezik", () => act(async () => ingest({ type: "pair_request", requestId: "1", name: "Telefon" }))],
    ["visszaállítási kérdés érkezik", () => act(async () => ingest({ type: "restore", pending: true }))],
    ["hibajelentő nyílik", () => act(async () => useSystemStore.getState().openErrorReport("manual"))],
  ];
  it.each(ways)("%s: egyetlen „cancel”, és utána újra kérdez", async (_name, dismiss) => {
    await pressClose(true);
    expect(question()).toBeTruthy();
    expect(answers).toEqual([]);
    await dismiss();
    expect(useSystemStore.getState().activeModal).not.toBe("close");
    expect(answers).toEqual(["cancel"]);
    await pressClose(true);
    expect(useSystemStore.getState().activeModal).toBe("close");
    expect(acks).toBe(2);
  });

  it("a kilépés megerősítésének elvetése a kérdéshez tér vissza, és annak az elvetése „cancel”", async () => {
    await pressClose(true);
    await click(document.querySelector('[data-testid="btn-close-quit"]'));
    await click(confirmQuit()!.querySelector("button"));
    expect(confirmQuit()).toBeNull();
    expect(question()).toBeTruthy();
    expect(answers).toEqual([]);
    await click(question()!.querySelector("button"));
    expect(answers).toEqual(["cancel"]);
  });

  it("a kilépés megerősítése sem marad a képen, ha más ablak nyílik", async () => {
    await pressClose(true);
    await click(document.querySelector('[data-testid="btn-close-quit"]'));
    expect(confirmQuit()).toBeTruthy();
    await act(async () => useSystemStore.getState().openModal("help"));
    await wait(0);
    expect(answers).toEqual(["cancel"]);
    expect(confirmQuit()).toBeNull();
  });
});

describe("a kérdés megválaszolása és ismétlése", () => {
  it("a tálcára választás nem küld „cancel”-t", async () => {
    await pressClose(true);
    await click(document.querySelector('[data-testid="btn-close-tray"]'));
    await wait(CLOSE_WAIT_MS + 50);
    expect(answers).toEqual(["tray"]);
    expect(question()).toBeNull();
  });

  it("a megerősített kilépés sem", async () => {
    await pressClose(true);
    await click(document.querySelector('[data-testid="btn-close-quit"]'));
    await click([...confirmQuit()!.querySelectorAll("button")].at(-1));
    await wait(CLOSE_WAIT_MS + 50);
    expect(answers).toEqual(["quit"]);
  });

  it("ha a kérdés már látszik, az újabb bezárásra is jelez", async () => {
    await pressClose(true);
    await pressClose(true);
    expect(acks).toBe(2);
    expect(answers).toEqual([]);
    expect(question()).toBeTruthy();
  });

  it("ha a kérdés nem tud megjelenni, nincs jelzés: az ablak magától zárul", async () => {
    await act(async () => root.render(null));
    await pressClose(true);
    expect(acks).toBe(0);
  });
});

describe("nem futó motor", () => {
  it.each(["ask", "quit"] as const)("%s beállításnál kérdés nélkül zár", async (pref) => {
    useSystemStore.setState({ closePref: pref });
    await pressClose(false);
    await wait(CLOSE_WAIT_MS + 50);
    expect(useSystemStore.getState().activeModal).toBeNull();
    expect(answers).toEqual(["tray"]);
  });

  it("ha a felület mégis kapcsolódik egy motorhoz, kérdez", async () => {
    useAppStore.setState({ connectionPhase: "connected" });
    await pressClose(false);
    expect(question()).toBeTruthy();
    expect(answers).toEqual([]);
  });
});

describe("kilépés a tálcáról", () => {
  it.each(["ask", "quit"] as const)("%s beállításnál, futó motorral is kérdés nélkül zár, és a függő állítás kimegy", async (pref) => {
    useSystemStore.setState({ closePref: pref });
    useAppStore.setState({ connectionPhase: "connected" });
    useDspStore.setState({
      presetsDoc: { version: 1, active: "A", presets: { A: { kind: "manual", bands: [{ type: 1, mode: 0, slope: 0, freq: 100, gain: 2, q: 1, width: 4 }], preamp: 0, eqMode: 0 } } },
      editZone: 0,
    });
    useDspStore.getState().selectPreset("A");
    useDspStore.getState().updateActiveBands((prev) => prev.map((b) => ({ ...b, gain: -6 })));
    const savedGain = () => useDspStore.getState().presetsDoc.presets.A!.bands[0]!.gain;
    expect(savedGain()).toBe(2);
    await pressClose("exiting");
    expect(savedGain()).toBe(-6);
    await wait(CLOSE_WAIT_MS + 50);
    expect(answers).toEqual(["tray"]);
    expect(question()).toBeNull();
  });

  it("a látható kérdés eltűnik, „cancel” nélkül", async () => {
    await pressClose(true);
    expect(question()).toBeTruthy();
    await pressClose("exiting");
    await wait(CLOSE_WAIT_MS + 50);
    expect(question()).toBeNull();
    expect(answers).toEqual(["tray"]);
  });
});
