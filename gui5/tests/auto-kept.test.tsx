// Automatikus profilváltás nem mentett hangzásról: a motor új profilként megőrizte, az ablak megkérdezi, maradjon-e.
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, expect, it, vi } from "vitest";

const sent: Array<Record<string, unknown>> = [];
vi.mock("@/ws/session", async (orig) => ({
  ...(await orig<typeof import("@/ws/session")>()),
  sendEngineMessage: (m: Record<string, unknown>) => {
    sent.push(m);
    return true;
  },
}));

import { AutoKeptDialog } from "@/components/dialogs/AutoKeptDialog";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { loadI18nAndRo } from "./measureHarness";

const DOC = {
  version: 1,
  active: "Fejes",
  presets: {
    Fejes: { kind: "manual", bands: [{ type: 1, mode: 0, slope: 0, freq: 200, gain: 2, q: 1, width: 4 }], preamp: -2, eqMode: 0 },
    Szoba: { kind: "ir", bands: [], preamp: 0, eqMode: 0, ir: { id: "abc123", name: "Szoba.wav", sr: 48000, ch: 2, frames: 2 } },
  },
};
let container: HTMLDivElement;
let root: Root;
const q = (id: string) => document.querySelector(`[data-testid="${id}"]`) as HTMLElement | null;
const click = (id: string) => act(() => q(id)!.click());
const valtas = (extra: object = {}) =>
  act(() => useToolsStore.getState().ingestServerMessage({ type: "auto_profile_switched", sink: "bt", profile: "Fejes", ...extra } as never));

beforeAll(() => loadI18nAndRo());
beforeEach(() => {
  localStorage.clear();
  sent.length = 0;
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useSystemStore.setState({ toasts: [] });
  useToolsStore.setState({ autoKept: null });
  useDspStore.setState({ presetsDoc: structuredClone(DOC), hasEngineState: true, editZone: 0 } as never);
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
  act(() => root.render(<AutoKeptDialog />));
});
afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

it("mentett hangzásról váltva nincs ablak, csak üzenet", () => {
  valtas();
  expect(q("dialog-auto-kept")).toBeNull();
  expect(useSystemStore.getState().toasts).toHaveLength(1);
});

it("nem mentett hangzásnál megmondja, mire váltott és milyen néven maradt meg; a Megtartom semmit nem küld", () => {
  valtas({ kept: "Szoba", keptKind: "ir" });
  const txt = q("dialog-auto-kept")!.textContent!;
  expect(txt).toContain("Átváltva erre: Fejes");
  expect(txt).toContain("„Szoba”");
  expect(useSystemStore.getState().toasts).toHaveLength(0);
  sent.length = 0;
  click("btn-auto-kept-keep");
  expect(useToolsStore.getState().autoKept).toBeNull();
  expect(sent).toEqual([]);
  expect(Object.keys(useDspStore.getState().presetsDoc.presets)).toContain("Szoba");
});

it("Visszaváltok rá: a megőrzött profil lesz az aktív, a szűrője betöltődik", () => {
  valtas({ kept: "Szoba", keptKind: "ir" });
  click("btn-auto-kept-back");
  expect(useDspStore.getState().presetsDoc.active).toBe("Szoba");
  expect(sent.some((m) => (m.type === "ir_select" && m.id === "abc123") || (m.type === "load_profile" && m.name === "Szoba"))).toBe(true);
});

it("Törlöm: a megőrzött profil és a szűrője törlődik, az éppen szóló profil aktív marad", () => {
  valtas({ kept: "Szoba", keptKind: "ir" });
  click("btn-auto-kept-drop");
  const doc = useDspStore.getState().presetsDoc;
  expect(Object.keys(doc.presets)).toEqual(["Fejes"]);
  expect(doc.active).toBe("Fejes");
  expect(sent.find((m) => m.type === "ir_delete")).toMatchObject({ id: "abc123" });
});
