import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { PresetEntry } from "@/dsp/presets";
import type { EqBandPayload } from "@/ws/protocol";

// A valódi store fut; csak a WS-küldés helyett gyűjtjük az üzeneteket
const sent: Array<{ type: string; [k: string]: unknown }> = [];

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: { type: string }) => {
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  subscribeSpectrum: () => () => {},
  subscribeEqResponse: () => () => {},
  getLastSpectrum: () => null,
  getLastEqResponse: () => null,
}));

import { useDspStore } from "@/store/dspStore";

const dsp = () => useDspStore.getState();
const bell: EqBandPayload = { type: 1, mode: 0, slope: 0, freq: 100, gain: -3, q: 1, width: 4 };
const eqEntry = (extra: Partial<PresetEntry> = {}): PresetEntry => ({
  kind: "manual",
  bands: [],
  preamp: 0,
  eqMode: 0,
  ...extra,
});

/** A motor kapcsolóinak állása az üzenetek után, a `ws_bridge.hpp` szabályával: a bekapcsolt EQ és Konvolver kizárja egymást */
function engineModules(): { eq: number; convolver: number } {
  const m = { eq: 0, convolver: 0 };
  for (const msg of sent) {
    if (msg.type === "set_module_eq") {
      m.eq = Number(msg.val);
      if (m.eq) m.convolver = 0;
    }
    if (msg.type === "set_module_convolver") {
      m.convolver = Number(msg.val);
      if (m.convolver) m.eq = 0;
    }
  }
  return m;
}

beforeEach(() => {
  vi.useFakeTimers();
  localStorage.clear();
  sent.length = 0;
  useDspStore.setState((s) => ({
    modules: { ...s.modules, eq: false, convolver: false },
    editZone: 0,
    presetsDoc: {
      version: 1,
      active: null,
      presets: {
        IR: eqEntry({ kind: "ir", ir: { id: "room1", name: "terem.wav" } } as Partial<PresetEntry>),
        Üres: eqEntry(),
        "Üres B/J": eqEntry({ eqSplit: true, bandsR: [] }),
        "Csak jobb": eqEntry({ eqSplit: true, bandsR: [bell] }),
        Sávos: eqEntry({ bands: [bell] }),
      },
    },
  }));
  dsp().selectPreset("IR");
});

afterEach(() => {
  vi.runOnlyPendingTimers();
  vi.useRealTimers();
});

describe("profilváltás IR-profil után: az előző impulzusválasz nem szólhat tovább", () => {
  it("az IR-profil bekapcsolja a Konvolvert", () => {
    expect(dsp().modules.convolver).toBe(true);
    expect(engineModules()).toEqual({ eq: 0, convolver: 1 });
  });

  it.each(["Üres", "Üres B/J"])("sáv nélküli profil (%s): a Konvolver és az EQ is ki", (name) => {
    dsp().selectPreset(name);
    expect(dsp().presetsDoc.active).toBe(name);
    expect(dsp().modules.convolver).toBe(false);
    expect(dsp().modules.eq).toBe(false);
    expect(engineModules()).toEqual({ eq: 0, convolver: 0 });
  });

  it.each(["Sávos", "Csak jobb"])("sávos profil (%s): EQ be, Konvolver ki", (name) => {
    dsp().selectPreset(name);
    expect(dsp().modules.eq).toBe(true);
    expect(engineModules()).toEqual({ eq: 1, convolver: 0 });
  });
});