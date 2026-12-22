import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { PresetEntry, PresetsDoc } from "@/dsp/presets";
import type { EqBandPayload, EqResponseMessage } from "@/ws/protocol";

// A valódi store és a valódi zárási folyamat fut; csak a WS-kapcsolat és a natív ablak ál
const h = vi.hoisted(() => ({
  log: [] as Array<{ type: string; [k: string]: unknown }>,
  connected: true,
  listeners: new Set<(r: EqResponseMessage) => void>(),
}));

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: { type: string }) => {
    if (h.connected) h.log.push(msg);
    return h.connected;
  },
  sendEngineBinary: () => true,
  subscribeSpectrum: () => () => {},
  subscribeEqResponse: (l: (r: EqResponseMessage) => void) => {
    h.listeners.add(l);
    return () => h.listeners.delete(l);
  },
  getLastSpectrum: () => null,
  getLastEqResponse: () => null,
}));
vi.mock("@/ws/nativeBridge", () => ({
  closeNativeWindow: (action: string) => h.log.push({ type: "CLOSE", action }),
}));

import { flushPendingDspSends, useDspStore } from "@/store/dspStore";
import { bindPageLeaveFlush, CLOSE_WAIT_MS, closeWindowSafely } from "./closeFlow";

const band = (gain: number): EqBandPayload => ({ type: 1, mode: 0, slope: 0, freq: 100, gain, q: 1, width: 4 });
const entry = (gain: number, extra: Partial<PresetEntry> = {}): PresetEntry => ({
  kind: "manual",
  bands: [band(gain)],
  preamp: -12,
  eqMode: 0,
  ...extra,
});

const types = () => h.log.map((m) => m.type);
const closes = () => h.log.filter((m) => m.type === "CLOSE").map((m) => m.action);
const savedDocs = () =>
  h.log.filter((m) => m.type === "save_presets").map((m) => JSON.parse(m.data as string) as PresetsDoc);
const setGain = (gain: number) =>
  useDspStore.getState().updateActiveBands((prev) => prev.map((b) => ({ ...b, gain })));

/** A motor válasza a zárás végére tett lekérdezésre */
function answer(): void {
  const ask = h.log.filter((m) => m.type === "get_eq_response").at(-1);
  expect(ask).toBeDefined();
  for (const l of [...h.listeners]) l({ type: "eq_response", seq: ask!.seq as number } as EqResponseMessage);
}

beforeEach(() => {
  vi.useFakeTimers();
  localStorage.clear();
  h.connected = true;
  h.listeners.clear();
  useDspStore.setState({
    presetsDoc: { version: 1, active: null, presets: { A: entry(2), B: entry(5) } },
    editZone: 0,
  });
  useDspStore.getState().selectPreset("A");
  vi.advanceTimersByTime(2000);
  h.log.length = 0;
});

afterEach(() => {
  vi.runOnlyPendingTimers();
  vi.useRealTimers();
});

describe("ablak bezárása függő módosítással", () => {
  it.each(["tray", "quit"] as const)("%s: előbb az EQ és a profil mentése megy ki, és csak a motor válasza után zár", (action) => {
    setGain(-6);
    expect(types()).not.toContain("set_eq");
    closeWindowSafely(action);
    // A set_eq-hez a store maga is kér görbét; a zárás a legutolsó lekérdezés válaszára vár
    expect(types()).toEqual(["set_eq", "get_eq_response", "save_presets", "get_eq_response"]);
    expect(savedDocs()[0]!.presets.A!.bands[0]!.gain).toBe(-6);
    answer();
    expect(types().slice(4)).toEqual(action === "quit" ? ["engine_quit", "CLOSE"] : ["CLOSE"]);
    expect(closes()).toEqual([action]);
    // Az időzítők nem küldik ki még egyszer, és az ablak sem zárul kétszer
    vi.advanceTimersByTime(3000);
    expect(savedDocs()).toHaveLength(1);
    expect(closes()).toHaveLength(1);
  });

  it("a csatornakésleltetés függő mentése is kimegy", () => {
    useDspStore.setState((s) => ({
      presetsDoc: { ...s.presetsDoc, presets: { ...s.presetsDoc.presets, A: entry(2, { delayLMs: 1, delayRMs: 0 }) } },
      modules: { ...s.modules, outstage: true },
    }));
    useDspStore.getState().setOutstage({ delayL: 3 });
    h.log.length = 0;
    closeWindowSafely("tray");
    expect(savedDocs().at(-1)!.presets.A!.delayLMs).toBe(3);
    answer();
  });

  it("néma motornál a korlát után akkor is zár, előbb nem", () => {
    expect(CLOSE_WAIT_MS).toBeLessThanOrEqual(300);
    closeWindowSafely("tray");
    vi.advanceTimersByTime(CLOSE_WAIT_MS - 1);
    expect(closes()).toEqual([]);
    vi.advanceTimersByTime(1);
    expect(closes()).toEqual(["tray"]);
    expect(h.listeners.size).toBe(0);
  });

  it("más kérés válaszára nem zár", () => {
    closeWindowSafely("tray");
    for (const l of [...h.listeners]) l({ type: "eq_response", seq: -5 } as EqResponseMessage);
    for (const l of [...h.listeners]) l({ type: "eq_response" } as EqResponseMessage);
    expect(closes()).toEqual([]);
    answer();
    expect(closes()).toEqual(["tray"]);
  });

  it("kapcsolat nélkül azonnal zár, és a profil a helyi tárba kerül", () => {
    setGain(-9);
    h.connected = false;
    closeWindowSafely("quit");
    expect(closes()).toEqual(["quit"]);
    expect(JSON.stringify({ ...localStorage })).toContain("-9");
  });

  it("dupla kérés egyszer zár, utána újra használható", () => {
    closeWindowSafely("tray");
    closeWindowSafely("tray");
    answer();
    expect(closes()).toEqual(["tray"]);
    closeWindowSafely("tray");
    answer();
    expect(closes()).toEqual(["tray", "tray"]);
  });
});

describe("oldal elhagyása és profilváltás", () => {
  it("újratöltéskor (pagehide) a függő mentés azonnal kimegy; leiratkozás után nem", () => {
    const off = bindPageLeaveFlush();
    setGain(-3);
    window.dispatchEvent(new Event("pagehide"));
    expect(types()).toEqual(["set_eq", "get_eq_response", "save_presets"]);
    off();
    setGain(-4);
    window.dispatchEvent(new Event("pagehide"));
    expect(savedDocs()).toHaveLength(1);
  });

  it("függő módosítás nélkül nem küld semmit", () => {
    flushPendingDspSends();
    expect(h.log).toEqual([]);
  });

  it("gyors profilváltásnál a régi profil függő mentése nem kerül a másik profilba", () => {
    setGain(-6);
    useDspStore.getState().selectPreset("B");
    closeWindowSafely("tray");
    answer();
    vi.advanceTimersByTime(3000);
    const last = savedDocs().at(-1)!;
    expect(last.active).toBe("B");
    expect(last.presets.B!.bands[0]!.gain).toBe(5);
    const eq = h.log.filter((m) => m.type === "set_eq").at(-1)!;
    expect((eq.bands as EqBandPayload[])[0]!.gain).toBe(5);
  });
});
