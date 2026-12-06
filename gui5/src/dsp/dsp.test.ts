import { beforeEach, describe, expect, it, vi } from "vitest";
import {
  compileBands,
  computeAutoPreamp,
  evalCompiledAt,
  sampleSpectrumAtFreq,
} from "./eqMath";
import {
  buildAeirFrame,
  buildAeisFrame,
  computeIrContentId,
  generateSampleIr,
} from "./irBinary";
import { buildApoExportText, uniquePresetName } from "./presets";

// WS session mock a dspStore üzeneteinek ellenőrzéséhez
const sentMessages: unknown[] = [];
const sentBinaries: Uint8Array[] = [];

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: unknown) => {
    sentMessages.push(msg);
    return true;
  },
  sendEngineBinary: (buf: ArrayBuffer | Uint8Array) => {
    sentBinaries.push(buf instanceof Uint8Array ? buf : new Uint8Array(buf));
    return true;
  },
  subscribeSpectrum: () => () => {},
  subscribeEqResponse: () => () => {},
  getLastSpectrum: () => null,
  getLastEqResponse: () => null,
}));

import { useDspStore } from "@/store/dspStore";

describe("EQ matematika és Auto Preamp", () => {
  it("bell szűrő (type=1) a középfrekvencián pontosan a megadott erősítést adja", () => {
    const compiled = compileBands(
      [{ type: 1, mode: 0, slope: 0, freq: 1000, gain: 6, q: 1.41, width: 4 }],
      48000
    );
    const res = evalCompiledAt(compiled, 1000, 48000);
    expect(res.magDb).toBeCloseTo(6.0, 1);
  });

  it("computeAutoPreamp negatív előerősítést javasol kiemelés esetén", () => {
    const res = computeAutoPreamp(
      [{ type: 1, mode: 0, slope: 0, freq: 100, gain: 8, q: 1.0, width: 4 }],
      [],
      false,
      48000
    );
    expect(res.peakDb).toBeGreaterThan(7.5);
    expect(res.recommendedPreamp).toBeLessThan(-7.5);
  });

  it("sampleSpectrumAtFreq 0..1 között mintavételez f0=0 warp tengelyen", () => {
    const levels = Array.from({ length: 160 }, (_, i) => i / 159);
    const low = sampleSpectrumAtFreq(30, levels, 0);
    const high = sampleSpectrumAtFreq(15000, levels, 0);
    expect(low).toBeGreaterThanOrEqual(0);
    expect(high).toBeLessThanOrEqual(1);
    expect(high).toBeGreaterThan(low);
  });
});

describe("APO export és profilnevek", () => {
  it("érvényes Equalizer APO szöveget generál Preamp és Filter sorokkal", () => {
    const txt = buildApoExportText({
      preamp: -4.5,
      bands: [
        { type: 1, mode: 0, slope: 0, freq: 100, gain: 4.5, q: 1.41, width: 4 },
        { type: 3, mode: 0, slope: 0, freq: 8000, gain: -2.0, q: 0.71, width: 4 },
      ],
    });
    expect(txt).toContain("Preamp: -4.50 dB");
    expect(txt).toContain("Filter 1: ON PK Fc 100.0 Hz Gain 4.50 dB Q 1.410");
    expect(txt).toContain("Filter 2: ON HS Fc 8000.0 Hz Gain -2.00 dB Q 0.710");
  });

  it("egyedi profilnevet képez ütközéskor", () => {
    expect(uniquePresetName("Teszt", { Teszt: 1, "Teszt (2)": 1 })).toBe("Teszt (3)");
  });
});

describe("IR bináris keretek (AEIR / AEIS)", () => {
  it("helyes AEIR és AEIS fejlécet és 16 hex karakteres determinisztikus ID-t épít", () => {
    const ir = generateSampleIr("room");
    const id = computeIrContentId(ir.sr, ir.channels);
    expect(id).toMatch(/^[0-9a-f]{16}$/);

    const aeir = buildAeirFrame(ir);
    const dv = new DataView(aeir.buffer, aeir.byteOffset, aeir.byteLength);
    const magic = String.fromCharCode(dv.getUint8(0), dv.getUint8(1), dv.getUint8(2), dv.getUint8(3));
    expect(magic).toBe("AEIR");
    expect(dv.getUint32(4, true)).toBe(1);
    expect(dv.getUint32(8, true)).toBe(ir.sr);
    expect(dv.getUint32(12, true)).toBe(ir.channels.length);

    const aeis = buildAeisFrame(id, ir);
    const dv2 = new DataView(aeis.buffer, aeis.byteOffset, aeis.byteLength);
    const magic2 = String.fromCharCode(
      dv2.getUint8(0),
      dv2.getUint8(1),
      dv2.getUint8(2),
      dv2.getUint8(3)
    );
    expect(magic2).toBe("AEIS");
  });
});

describe("dspStore WS parancsok és kölcsönös kizárás", () => {
  beforeEach(() => {
    sentMessages.length = 0;
    sentBinaries.length = 0;
  });

  it("Convolver bekapcsolásakor az EQ kikapcsol (kölcsönös kizárás)", () => {
    const store = useDspStore.getState();
    store.setModuleEnabled("eq", true);
    sentMessages.length = 0;
    store.setModuleEnabled("convolver", true);
    expect(useDspStore.getState().modules.convolver).toBe(true);
    expect(useDspStore.getState().modules.eq).toBe(false);
    expect(sentMessages).toContainEqual({ type: "set_module_convolver", val: 1 });
  });

  it("modul-paraméterek a ws-protokoll.md szerinti üzenettípust küldik", () => {
    const st = useDspStore.getState();
    st.setCrossfeed({ fcut: 650, feed: 9.5 }, 1);
    st.setLimiter({ threshold: -2.0, alr: true });
    st.setLoudness({ volume: -10, mode: 0, hclip: true });
    st.setBass({ amount: 4.5, floorActive: true });
    st.setStereo({ stereoBase: 0.35, softclip: true });
    st.setMono({ subsonicHz: 20, amount: 60, freqHz: 110 });
    st.setAutogain({ target: -16, maxGain: 8 });
    st.setOutstage({ delayL: 1.5, dither: 1, bits: 16 });
    st.setMagic({ amount: 120, character: 1, content: 2 });
    st.sendWayEq(0, true, [{ type: "bell", freq: 65, gain: -3, q: 2.5 }]);

    const types = sentMessages.map((m) => (m as { type: string }).type);
    expect(types).toContain("set_crossfeed");
    expect(types).toContain("set_limiter");
    expect(types).toContain("set_loudness");
    expect(types).toContain("set_bass");
    expect(types).toContain("set_stereo");
    expect(types).toContain("set_mono");
    expect(types).toContain("set_autogain");
    expect(types).toContain("set_outstage");
    expect(types).toContain("set_magic");
    expect(types).toContain("set_way_eq");

    // Mono subsonic közvetlenül Hz-et küld (nem indexet!)
    const monoMsg = sentMessages.find((m) => (m as { type: string }).type === "set_mono") as {
      subsonic: number;
    };
    expect(monoMsg.subsonic).toBe(20);

    // Outstage bits közvetlenül 16 | 24 értéket küld
    const osMsg = sentMessages.find((m) => (m as { type: string }).type === "set_outstage") as {
      bits: number;
    };
    expect(osMsg.bits).toBe(16);
  });

  it("A/B összehasonlítás a pontos motorparancsokat küldi (conv, nem convolver)", () => {
    const st = useDspStore.getState();
    st.setModuleCompare("conv", true);
    st.setModuleCompare("stereo", true);
    expect(sentMessages).toContainEqual({ type: "set_conv_compare", compare: 1 });
    expect(sentMessages).toContainEqual({ type: "set_stereo_compare", compare: 1 });
  });
});
