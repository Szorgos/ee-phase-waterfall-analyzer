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
  decodeWavBuffer,
  generateSampleIr,
  IrChannelCountError,
  isSupportedIrChannelCount,
} from "./irBinary";
import { buildApoExportText, LEGACY_TYPES, normBand, sanitizePresetsDoc, uniquePresetName } from "./presets";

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

/** N csatornás, 32 bites float WAV a dekóder teszteléséhez: a c. csatornán (c+1)·0,1 érték a c. mintán. */
function floatWav(numCh: number, frames: number, sr = 48000): ArrayBuffer {
  const dataBytes = frames * numCh * 4;
  const buf = new ArrayBuffer(44 + dataBytes);
  const dv = new DataView(buf);
  const w = (off: number, s: string) => [...s].forEach((ch, i) => dv.setUint8(off + i, ch.charCodeAt(0)));
  w(0, "RIFF");
  dv.setUint32(4, 36 + dataBytes, true);
  w(8, "WAVE");
  w(12, "fmt ");
  dv.setUint32(16, 16, true);
  dv.setUint16(20, 3, true);
  dv.setUint16(22, numCh, true);
  dv.setUint32(24, sr, true);
  dv.setUint32(28, sr * numCh * 4, true);
  dv.setUint16(32, numCh * 4, true);
  dv.setUint16(34, 32, true);
  w(36, "data");
  dv.setUint32(40, dataBytes, true);
  for (let c = 0; c < numCh; c++) dv.setFloat32(44 + (c * numCh + c) * 4, (c + 1) * 0.1, true);
  return buf;
}

describe("IR csatornaszám: 4 csatornás true stereo és a 3 / 5+ csatorna elutasítása", () => {
  it("4 csatornás WAV: mind a 4 csatorna (LL, LR, RL, RR) megmarad, és az AEIR-keret 4 csatornát visz", () => {
    const dec = decodeWavBuffer(floatWav(4, 64), "ts.wav");
    expect(dec).not.toBeNull();
    expect(dec!.channels.length).toBe(4);
    // A c. csatorna egyetlen nem nulla mintája a c. helyen: a sorrend nem keveredik
    for (let c = 0; c < 4; c++) {
      expect(dec!.channels[c]![c]).toBeCloseTo((c + 1) * 0.1, 6);
      expect(dec!.channels[c]!.reduce((a, v) => a + Math.abs(v), 0)).toBeCloseTo((c + 1) * 0.1, 6);
    }
    const aeir = buildAeirFrame(dec!);
    const dv = new DataView(aeir.buffer, aeir.byteOffset, aeir.byteLength);
    expect(dv.getUint32(12, true)).toBe(4);
    const nameLen = dv.getUint32(20, true);
    expect(aeir.byteLength).toBe(24 + nameLen + 64 * 4 * 4);
    // Interleaved sorrend: az 1. képkocka 2. mintája az LR csatorna (index 1) 1. mintája
    const base = 24 + nameLen;
    expect(dv.getFloat32(base + (1 * 4 + 1) * 4, true)).toBeCloseTo(0.2, 6);
    expect(dv.getFloat32(base + (3 * 4 + 3) * 4, true)).toBeCloseTo(0.4, 6);
  });

  it("3 és 5 csatornás WAV: IrChannelCountError a tényleges csatornaszámmal (nincs csendes csonkolás)", () => {
    for (const n of [3, 5, 6]) {
      let err: unknown = null;
      try {
        decodeWavBuffer(floatWav(n, 32), `x${n}.wav`);
      } catch (e) {
        err = e;
      }
      expect(err).toBeInstanceOf(IrChannelCountError);
      expect((err as IrChannelCountError).channels).toBe(n);
    }
    expect(isSupportedIrChannelCount(1) && isSupportedIrChannelCount(2) && isSupportedIrChannelCount(4)).toBe(true);
  });

  it("mono és sztereó WAV változatlanul 1 és 2 csatornát ad", () => {
    expect(decodeWavBuffer(floatWav(1, 16), "m.wav")!.channels.length).toBe(1);
    expect(decodeWavBuffer(floatWav(2, 16), "s.wav")!.channels.length).toBe(2);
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

  it("IR-profil választásakor set_module_convolver előbb érkezik, mint az ir_select", () => {
    const fixture = {
      version: 1,
      active: null as null,
      presets: {
        IrA: {
          kind: "ir" as const,
          bands: [] as [],
          preamp: 0,
          eqMode: 0,
          ir: { id: "abcdef0123456789", name: "teszt.wav", sr: 48000, ch: 2, frames: 4096 },
        },
      },
    };
    const doc = sanitizePresetsDoc(JSON.stringify(fixture));
    useDspStore.setState({ presetsDoc: doc, modules: { ...useDspStore.getState().modules, convolver: false } });
    sentMessages.length = 0;

    useDspStore.getState().selectPreset("IrA");

    const types = sentMessages.map((m) => (m as { type: string }).type);
    const idxConvolver = types.indexOf("set_module_convolver");
    const idxIrSelect = types.indexOf("ir_select");

    expect(idxConvolver).toBeGreaterThanOrEqual(0);
    expect(idxIrSelect).toBeGreaterThanOrEqual(0);
    expect(idxConvolver).toBeLessThan(idxIrSelect);
    expect(useDspStore.getState().modules.convolver).toBe(true);
  });
});

describe("Profilok adatvesztés-mentes kompatibilitása (4.0 presets.json)", () => {
  beforeEach(() => {
    sentMessages.length = 0;
    sentBinaries.length = 0;
  });

  it("megőrzi az összes profilt, ismeretlen extra mezőt, delayLMs/RMs-t, 40 sávot és helyesen alakítja a régi szöveges típusokat", () => {
    const fortyBands = Array.from({ length: 40 }, (_, i) => ({
      type: 1,
      mode: 0,
      slope: 0,
      freq: 25 + i * 450,
      gain: Number(((i % 5) - 2).toFixed(2)),
      q: 1.41,
      width: 4.0,
    }));

    const fixture = {
      version: 1,
      active: "ImportDelay",
      customDocMeta: { schema: "4.0", keepMe: 42 },
      presets: {
        ManualOne: {
          kind: "manual",
          bands: [{ type: 1, mode: 0, slope: 0, freq: 100, gain: 3.5, q: 1.2, width: 4.0 }],
          preamp: -3.5,
          eqMode: 0,
          created: "2026-01-01T10:00:00.000Z",
          updated: "2026-01-02T10:00:00.000Z",
        },
        AutoEqHeadphone: {
          kind: "autoeq",
          source: "oratory1990",
          bands: [{ type: 1, mode: 6, slope: 0, freq: 105, gain: 5.5, q: 0.71, width: 4.0 }],
          preamp: -6.0,
          eqMode: 0,
        },
        ImportDelay: {
          kind: "import",
          bands: [{ type: 1, mode: 0, slope: 0, freq: 63, gain: -4.0, q: 2.0, width: 4.0 }],
          preamp: 0,
          eqMode: 1,
          delayLMs: 1.75,
          delayRMs: 0.25,
          convL: "room_left.wav",
          extraFlag: { nested: true },
        },
        RoomProfile: {
          kind: "room",
          roomTarget: "room_balanced",
          bands: [{ type: 1, mode: 0, slope: 0, freq: 80, gain: -5.2, q: 3.1, width: 4.0 }],
          preamp: 0,
          eqMode: 0,
        },
        IrProfile: {
          kind: "ir",
          bands: [],
          preamp: 0,
          eqMode: 0,
          ir: {
            id: "0123456789abcdef",
            name: "szoba_48k.wav",
            sr: 48000,
            ch: 2,
            frames: 8192,
            customIrTag: "keep",
          },
        },
        SplitProfile: {
          kind: "manual",
          eqSplit: true,
          bands: [{ type: 1, mode: 0, slope: 0, freq: 120, gain: 2.0, q: 1.0, width: 4.0 }],
          bandsR: [{ type: 3, mode: 0, slope: 1, freq: 6000, gain: -1.5, q: 0.8, width: 4.0 }],
          preamp: -2.0,
          eqMode: 0,
        },
        LegacyTextTypes: {
          kind: "manual",
          bands: [
            { type: "peaking", freq: 100, gain: 3.0, q: 1.4 },
            { type: "lowshelf", freq: 80, gain: 2.5, q: 0.7 },
            { type: "highshelf", freq: 10000, gain: -2.0, q: 0.7 },
            { type: "lowpass", freq: 18000, gain: 0, q: 0.7 },
            { type: "highpass", freq: 30, gain: 0, q: 0.7 },
          ],
          preamp: -3.0,
          eqMode: "iir",
        },
        FortyBandsProfile: {
          kind: "import",
          bands: fortyBands,
          preamp: -2.0,
          eqMode: 0,
          extraField: "ne-torold",
        },
      },
    };

    // Betöltés -> mentés (round-trip)
    const sanitized = sanitizePresetsDoc(JSON.stringify(fixture));
    const roundTripped = JSON.parse(JSON.stringify(sanitized));

    // Doc-szintű extra mező és minden profil megmarad
    expect(roundTripped.customDocMeta).toEqual({ schema: "4.0", keepMe: 42 });
    expect(Object.keys(roundTripped.presets)).toEqual(Object.keys(fixture.presets));

    // Minden profiltartalom és extra mező változatlanul megmarad
    expect(roundTripped.presets.ManualOne).toEqual(fixture.presets.ManualOne);
    expect(roundTripped.presets.AutoEqHeadphone).toEqual(fixture.presets.AutoEqHeadphone);
    expect(roundTripped.presets.ImportDelay).toEqual(fixture.presets.ImportDelay);
    expect(roundTripped.presets.RoomProfile).toEqual(fixture.presets.RoomProfile);
    expect(roundTripped.presets.IrProfile).toEqual(fixture.presets.IrProfile);
    expect(roundTripped.presets.SplitProfile).toEqual(fixture.presets.SplitProfile);

    // 40 sáv NINCS 32-re vágva
    expect(roundTripped.presets.FortyBandsProfile.bands).toHaveLength(40);
    expect(roundTripped.presets.FortyBandsProfile.extraField).toBe("ne-torold");

    // Régi szöveges típusok átalakítása a 4.0 normBand szerint (mode=6, slope=0, width=4.0)
    const legBands = roundTripped.presets.LegacyTextTypes.bands;
    expect(legBands.map((b: { type: number }) => b.type)).toEqual([
      LEGACY_TYPES.peaking,
      LEGACY_TYPES.lowshelf,
      LEGACY_TYPES.highshelf,
      LEGACY_TYPES.lowpass,
      LEGACY_TYPES.highpass,
    ]);
    for (const b of legBands) {
      expect(b.mode).toBe(6);
      expect(b.slope).toBe(0);
      expect(b.width).toBe(4.0);
    }
    expect(roundTripped.presets.LegacyTextTypes.eqMode).toBe(0);

    // NaN / tartományon kívüli sávmezők biztonságos szűrése
    const bad = normBand({ type: 99, mode: -5, slope: 9, freq: Number.NaN, gain: Number.NaN, q: Number.NaN, width: Number.NaN });
    expect(bad).not.toBeNull();
    expect(bad!.type).toBe(11);
    expect(bad!.mode).toBe(0);
    expect(bad!.slope).toBe(3);
    expect(Number.isFinite(bad!.freq)).toBe(true);
    expect(Number.isFinite(bad!.gain)).toBe(true);
    expect(Number.isFinite(bad!.q)).toBe(true);
    expect(bad!.width).toBe(4.0);

    // delayLMs / delayRMs betöltése bekapcsolja az outstage modult és elküldi a késleltetést
    useDspStore.setState({ presetsDoc: sanitized, modules: { ...useDspStore.getState().modules, outstage: false } });
    useDspStore.getState().selectPreset("ImportDelay");
    expect(useDspStore.getState().modules.outstage).toBe(true);
    expect(useDspStore.getState().outstage.delayL).toBe(1.75);
    expect(useDspStore.getState().outstage.delayR).toBe(0.25);
    expect(sentMessages).toContainEqual({ type: "set_module_outstage", val: 1 });
    expect(sentMessages.some((m) => (m as { type: string; delayL?: number }).type === "set_outstage" && (m as { delayL?: number }).delayL === 1.75)).toBe(true);

    // 40 sávos profil betöltésekor jelzés (presetNotice), miközben a 40 sáv a profilban érintetlen
    useDspStore.getState().selectPreset("FortyBandsProfile");
    expect(useDspStore.getState().presetNotice).toContain("40");
    expect(useDspStore.getState().presetsDoc.presets.FortyBandsProfile!.bands).toHaveLength(40);

    // Mentéskor delayLMs / delayRMs belekerül, ha az outstage be van kapcsolva és van késleltetés
    useDspStore.getState().setModuleEnabled("outstage", true);
    useDspStore.getState().setOutstage({ delayL: 2.5, delayR: 0.5 });
    useDspStore.getState().savePresetAs("UjDelayProfil");
    const saved = useDspStore.getState().presetsDoc.presets.UjDelayProfil!;
    expect(saved.delayLMs).toBe(2.5);
    expect(saved.delayRMs).toBe(0.5);
    expect(useDspStore.getState().presetsDoc.customDocMeta).toEqual({ schema: "4.0", keepMe: 42 });
  });
});
