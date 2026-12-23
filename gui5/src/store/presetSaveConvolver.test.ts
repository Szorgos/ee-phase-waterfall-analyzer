import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { PresetEntry, PresetsDoc } from "@/dsp/presets";
import type { EqBandPayload } from "@/ws/protocol";

// A valódi store fut; a WS-küldés helyett a motor IR-kezelésének kis mása válaszol (`ws_bridge.hpp`: handleBinary,
// ir_select, ir_delete, set_module_*), hogy a teszt azt ellenőrizze, ami visszatöltéskor szólna.
const h = vi.hoisted(() => {
  const engine = {
    eq: false,
    convolver: false,
    ir: null as null | { name: string; id: string; sr: number; channels: number; frames: number; preview: number[]; raw: string },
    library: new Map<string, NonNullable<unknown>>(),
    storeOk: true,
    sent: [] as Array<{ type: string; [k: string]: unknown }>,
    out: [] as Array<Record<string, unknown>>,
  };
  return { engine, parse: null as null | ((b: Uint8Array) => { name: string; sr: number; channels: Float32Array[]; frames: number }) };
});

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: { type: string; [k: string]: unknown }) => {
    const e = h.engine;
    e.sent.push(msg);
    if (msg.type === "set_module_eq") {
      e.eq = Boolean(msg.val);
      if (e.eq) e.convolver = false;
    }
    if (msg.type === "set_module_convolver") {
      e.convolver = Boolean(msg.val);
      if (e.convolver) e.eq = false;
    }
    if (msg.type === "ir_delete") e.library.delete(msg.id as string);
    if (msg.type === "ir_select") {
      const found = e.library.get(msg.id as string) as typeof e.ir;
      if (found) {
        e.ir = { ...found, id: msg.id as string };
        e.out.push({ type: "state", reason: "ir" });
      } else e.out.push({ type: "ir_missing", id: msg.id });
    }
    return true;
  },
  sendEngineBinary: (buf: Uint8Array) => {
    const e = h.engine;
    const tag = String.fromCharCode(...buf.subarray(0, 4));
    const dv = new DataView(buf.buffer, buf.byteOffset, buf.byteLength);
    const idLen = tag === "AEIS" ? dv.getUint32(8, true) : 0;
    const id = tag === "AEIS" ? new TextDecoder().decode(buf.subarray(12, 12 + idLen)) : "";
    const aeir = tag === "AEIS" ? buf.subarray(12 + idLen) : buf;
    const dec = h.parse!(aeir);
    const ir = {
      name: dec.name,
      id: "",
      sr: dec.sr,
      channels: dec.channels.length,
      frames: dec.frames,
      preview: enginePreview(dec.channels, dec.frames),
      raw: dec.channels.map((c) => Array.from(c).join()).join("|"),
    };
    if (tag === "AEIS") {
      if (e.storeOk) e.library.set(id, ir);
      e.out.push({ type: "ir_stored", id, ok: e.storeOk });
    } else {
      e.ir = ir;
      e.out.push({ type: "state", reason: "ir" });
    }
    return true;
  },
  subscribeSpectrum: () => () => {},
  subscribeEqResponse: () => () => {},
  getLastSpectrum: () => null,
  getLastEqResponse: () => null,
}));

import { parseAeirFrame, type DecodedIr } from "@/dsp/irBinary";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";

h.parse = (b) => parseAeirFrame(b.slice().buffer as ArrayBuffer)!;

/** Rövid IR-nél minden pont egy minta: a motor burkolója (három tizedesre kerekítve) */
function enginePreview(channels: Float32Array[], frames: number): number[] {
  const abs = Array.from({ length: frames }, (_, i) => Math.max(...channels.map((c) => Math.abs(c[i]!))));
  const peak = Math.max(...abs, 1e-9);
  return abs.map((v) => +Math.min(1, Math.max(0, (20 * Math.log10(Math.max(v / peak, 1e-6)) + 60) / 60)).toFixed(3));
}

const band = (gain: number): EqBandPayload => ({ type: 1, mode: 0, slope: 0, freq: 100, gain, q: 1, width: 4 });
const eqEntry = (gain: number): PresetEntry => ({ kind: "manual", bands: [band(gain)], preamp: -12, eqMode: 0 });
const ir = (name: string, ...samples: number[]): DecodedIr => ({
  name,
  sr: 48000,
  channels: [new Float32Array(samples), new Float32Array(samples)],
  frames: samples.length,
});

const dsp = () => useDspStore.getState();
const doc = () => dsp().presetsDoc;
const toasts = () => useSystemStore.getState().toasts.map((t) => t.text);

/** A motor válaszainak kézbesítése */
function deliver(): void {
  const e = h.engine;
  for (const m of e.out.splice(0)) {
    const full =
      m.type === "state"
        ? { ...m, modules: { eq: e.eq, convolver: e.convolver }, ir: e.ir && { ...e.ir, raw: undefined } }
        : m;
    dsp().ingestServerMessage(full as never);
  }
}

beforeEach(() => {
  vi.useFakeTimers();
  localStorage.clear();
  window.AQ_I18N = { hu: { "preset.irSaveNoData": "nincs adat: {name}", "preset.irSaveFailed": "nincs tárolva: {name}" } };
  useAppStore.setState({ lang: "hu" });
  useSystemStore.setState({ toasts: [] });
  Object.assign(h.engine, { eq: false, convolver: false, ir: null, storeOk: true });
  h.engine.library.clear();
  h.engine.sent.length = 0;
  h.engine.out.length = 0;
  dsp().clearIr();
  useDspStore.setState((s) => ({
    caps: [],
    editZone: 0,
    hasEngineState: true,
    outstage: { ...s.outstage, delayL: 0, delayR: 0 },
    modules: { ...s.modules, eq: false, convolver: false, outstage: false },
    presetsDoc: { version: 1, active: null, presets: { A: eqEntry(2), B: eqEntry(5) } },
  }));
  dsp().selectPreset("A");
  vi.advanceTimersByTime(2000);
});

afterEach(() => {
  vi.runOnlyPendingTimers();
  vi.useRealTimers();
});

describe("Mentés új profilként, amikor a Convolver szól", () => {
  it("tallózott szűrő: visszatöltéskor ugyanaz a szűrő szól, Convolver BE, EQ KI", () => {
    dsp().uploadIr(ir("terem.wav", 1, 0.5, -0.25));
    deliver();
    const raw = h.engine.ir!.raw;
    dsp().savePresetAs("Szoba");
    deliver();
    expect(doc().active).toBe("Szoba");
    expect(doc().presets.Szoba).toMatchObject({ kind: "ir", bands: [], preamp: 0, ir: { name: "terem.wav", ch: 2, frames: 3 } });
    // A motor is megkapta a profilt
    const last = h.engine.sent.filter((m) => m.type === "save_presets").at(-1)!;
    expect((JSON.parse(last.data as string) as PresetsDoc).presets.Szoba!.kind).toBe("ir");

    dsp().selectPreset("B");
    deliver();
    expect(h.engine).toMatchObject({ eq: true, convolver: false });
    // Közben más szűrő szól, hogy a visszatöltés valóban cserélje
    dsp().uploadIr(ir("masik.wav", 1, 0, 0));
    deliver();
    dsp().selectPreset("Szoba");
    deliver();
    expect(h.engine).toMatchObject({ eq: false, convolver: true });
    expect(h.engine.ir!.raw).toBe(raw);
    expect(dsp().modules).toMatchObject({ eq: false, convolver: true });
    expect(toasts()).toEqual([]);
  });

  it("betöltött IR-profil másolata: a tárban lévő szűrőre hivatkozik, adat nélkül is", () => {
    dsp().uploadIr(ir("terem.wav", 1, 0.5), true);
    deliver();
    dsp().selectPreset("B");
    dsp().uploadIr(ir("masik.wav", 1, 0)); // a felületen már más adat van
    dsp().selectPreset("terem");
    deliver();
    dsp().savePresetAs("Másolat");
    expect(doc().active).toBe("Másolat");
    expect(doc().presets["Másolat"]!.ir!.id).toBe(doc().presets.terem!.ir!.id);
  });

  it("a késleltetés és a fázissimítás is a profilba kerül, az EQ sávjai nem", () => {
    useDspStore.setState((s) => ({
      caps: ["phase_smooth"],
      modules: { ...s.modules, outstage: true },
      outstage: { ...s.outstage, delayL: 1.5, delayR: 0 },
    }));
    dsp().uploadIr(ir("terem.wav", 1, 0.5));
    deliver();
    dsp().savePresetAs("Szoba");
    deliver();
    expect(doc().presets.Szoba).toMatchObject({ kind: "ir", bands: [], delayLMs: 1.5, delayRMs: 0 });
    expect(doc().presets.Szoba).toHaveProperty("phase_smooth");
  });

  it("a még el nem mentett EQ-állítás a régi profilba kerül", () => {
    dsp().updateActiveBands((prev) => prev.map((b) => ({ ...b, gain: -6 })));
    dsp().uploadIr(ir("terem.wav", 1, 0.5));
    deliver();
    dsp().savePresetAs("Szoba");
    deliver();
    expect(doc().presets.A!.bands[0]!.gain).toBe(-6);
    expect(doc().active).toBe("Szoba");
  });

  it("mentés közbeni profilváltás: a profil elkészül, de a választott marad aktív", () => {
    dsp().uploadIr(ir("terem.wav", 1, 0.5));
    deliver();
    dsp().savePresetAs("Szoba");
    dsp().selectPreset("B");
    deliver();
    expect(doc().presets.Szoba!.kind).toBe("ir");
    expect(doc().active).toBe("B");
  });
});

describe("amikor a szűrő nem menthető, nem készül profil, és a felület szól", () => {
  const names = () => Object.keys(doc().presets).sort();
  const loaded = (extra: object = {}) => ({
    type: "state",
    reason: "full",
    modules: { eq: 0, convolver: 1 },
    ir: { name: "terem.wav", id: "", sr: 48000, channels: 2, frames: 2, preview: [1, 0.9], ...extra },
  });

  it("a motor állította vissza a szűrőt, a felületen nincs adata", () => {
    dsp().ingestServerMessage(loaded() as never);
    dsp().savePresetAs("Szoba");
    expect(toasts()).toEqual(["nincs adat: Szoba"]);
    vi.advanceTimersByTime(30000);
    expect(names()).toEqual(["A", "B"]);
    expect(doc().active).toBe("A");
  });

  it("azonos nevű és hosszú, de más tartalmú szűrő szól, mint ami a felületen van", () => {
    dsp().uploadIr(ir("terem.wav", 1, 0.001));
    deliver();
    dsp().ingestServerMessage(loaded() as never);
    dsp().savePresetAs("Szoba");
    deliver();
    expect(names()).toEqual(["A", "B"]);
    expect(toasts()).toEqual(["nincs adat: Szoba"]);
  });

  it("törölt IR-profil tovább szóló szűrője: az azonosító már nem elég", () => {
    dsp().ingestServerMessage(loaded({ id: "toroltazonosito" }) as never);
    dsp().savePresetAs("Szoba");
    expect(names()).toEqual(["A", "B"]);
    expect(toasts()).toEqual(["nincs adat: Szoba"]);
  });

  it.each<[string, () => void]>([
    ["a motor nem tudta a tárba írni", () => deliver()],
    ["a motor nem válaszolt", () => vi.advanceTimersByTime(20000)],
  ])("%s", (_name, answer) => {
    dsp().uploadIr(ir("terem.wav", 1, 0.5));
    deliver();
    h.engine.storeOk = false;
    dsp().savePresetAs("Szoba");
    expect(names()).toEqual(["A", "B"]);
    answer();
    expect(names()).toEqual(["A", "B"]);
    expect(toasts()).toEqual(["nincs tárolva: Szoba"]);
  });
});

describe("az EQ-s mentés változatlan", () => {
  it.each<[string, () => void]>([
    ["szóló EQ", () => {}],
    [
      "korábban betöltött, de kikapcsolt Convolver",
      () => {
        dsp().uploadIr(ir("terem.wav", 1, 0.5));
        deliver();
        dsp().setModuleEnabled("eq", true);
      },
    ],
  ])("%s", (_name, prepare) => {
    prepare();
    dsp().savePresetAs("Új");
    const { created, updated, ...rest } = doc().presets["Új"]!;
    expect(created).toBe(updated);
    expect(rest).toEqual({
      kind: "manual",
      bands: [band(2)],
      preamp: -12,
      eqMode: 0,
      ...(dsp().eqLowBands === null ? {} : { eqLowBands: dsp().eqLowBands }),
    });
    expect(doc().active).toBe("Új");
  });
});
