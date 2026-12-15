import { createRequire } from "node:module";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementResultMessage } from "@/ws/protocol";
import type { AqulifyImportApi } from "@/utils/sharedScripts";

const sentMessages: ClientMessage[] = [];
const sentBinaries: Uint8Array[] = [];

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sentMessages.push(msg);
    return true;
  },
  sendEngineBinary: (data: ArrayBuffer | Uint8Array) => {
    sentBinaries.push(data instanceof Uint8Array ? data : new Uint8Array(data));
    return true;
  },
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
  switchToClassicUi: () => {},
}));

import { BURN_IN_MODULES, BURN_IN_SAVED_KEY } from "@/dsp/burnInEngine";
import {
  applyImportedConfig,
  parseImportText,
  saveCurrentRoomAsProfile,
  skippedReasonText,
} from "@/dsp/importApply";
import { compileBands, evalCompiledAt } from "@/dsp/eqMath";
import { translate } from "@/i18n";
import { computeRoomPreampDb } from "@/dsp/roomMath";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";

const require = createRequire(import.meta.url);
// Valódi, közös repóbeli import_parser.js betöltése (nincs mock!)
const sharedImportParser = require("../../import_parser.js") as AqulifyImportApi;

function makeTinyWavFile(name: string): File {
  // 48 kHz, 1 csatorna, 16-bit PCM, 4 minta (RIFF WAVE)
  const frames = 4;
  const dataSize = frames * 2;
  const buf = new ArrayBuffer(44 + dataSize);
  const dv = new DataView(buf);
  const writeStr = (off: number, s: string) => {
    for (let i = 0; i < s.length; i++) dv.setUint8(off + i, s.charCodeAt(i));
  };
  writeStr(0, "RIFF");
  dv.setUint32(4, 36 + dataSize, true);
  writeStr(8, "WAVE");
  writeStr(12, "fmt ");
  dv.setUint32(16, 16, true);
  dv.setUint16(20, 1, true); // PCM
  dv.setUint16(22, 1, true); // mono
  dv.setUint32(24, 48000, true);
  dv.setUint32(28, 96000, true);
  dv.setUint16(32, 2, true);
  dv.setUint16(34, 16, true);
  writeStr(36, "data");
  dv.setUint32(40, dataSize, true);
  dv.setInt16(44, 16384, true);
  return {
    name,
    size: buf.byteLength,
    arrayBuffer: async () => buf,
  } as unknown as File;
}

const SAMPLE_MEASUREMENT: MeasurementResultMessage = {
  type: "measurement_result",
  channel: "both",
  snr_db: 42.5,
  peak_db: -12.3,
  recommended_preamp_db: -4.0,
  speaker_low_cutoff_hz: 45,
  point_count: 3,
  points: [
    { id: 1, snr_db: 41.2, peak_db: -13.0 },
    { id: 2, snr_db: 43.1, peak_db: -12.1 },
    { id: 3, snr_db: 42.8, peak_db: -12.4 },
  ],
  freqs: [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000],
  measured_dbs: [-8, 6, 3, -1, 0, 0, -1, -2, -3, -5],
  target_dbs: [4, 4, 3, 1, 0, 0, -1, -2, -3, -3],
  measured_left_dbs: [-8, 7, 3, -1, 0, 0, -1, -2, -3, -5],
  measured_right_dbs: [-8, 5, 2, -1, 0, 0, -1, -2, -3, -5],
  bands: [{ type: 1, freq: 50, gainDb: -4.5, q: 3.2 }],
  bands_left: [
    { type: 1, freq: 50, gainDb: -5.0, q: 3.5 },
    { type: 1, freq: 200, gainDb: 2.5, q: 1.8 },
  ],
  bands_right: [{ type: 1, freq: 52, gainDb: -3.5, q: 3.0 }],
  delay_ms: 0,
  inverted: false,
  lr_level_diff_db: 1.4,
  human_summary_hu: "Jó mérés (3 pont).",
  human_summary_en: "Good measurement (3 points).",
};

function resetAll() {
  sentMessages.length = 0;
  sentBinaries.length = 0;
  localStorage.clear();
  useDspStore.setState({
    modules: {
      eq: false,
      convolver: false,
      loudness: false,
      magic: false,
      crossfeed: false,
      stereo: false,
      bass: false,
      mono: false,
      autogain: false,
      limiter: false,
      outstage: false,
    },
    bands: [],
    bandsR: [],
    eqSplit: false,
    preamp: 0,
    presetsDoc: { version: 1, active: null, presets: {} },
  });
  useToolsStore.setState((prev) => ({
    autoProfile: {
      enabled: false,
      mappings: { headphones: "", speakers: "", usb_dac: "" },
    },
    room: {
      ...prev.room,
      step: 1,
      selectedMicId: "default",
      channel: "both",
      cal: null,
      calError: null,
      levelDb: -20,
      result: null,
      eqMode: "split",
      target: "room_balanced",
      bassDb: 4.0,
      trebleDb: -3.0,
      kneeHz: 160,
      smoothing: "var",
      headroomDb: -4.0,
      applied: false,
      preApplySnapshot: null,
    },
    burnIn: {
      running: false,
      stopping: false,
      durationMin: 10,
      elapsedSec: 0,
      totalSec: 600,
      done: false,
      error: null,
      savedModules: null,
    },
  }));
}

describe("3c WS-egyezés és biztonság (valódi import_parser.js + régi HTML sorszámok alapján)", () => {
  beforeEach(() => resetAll());
  afterEach(() => vi.clearAllMocks());

  it("1. AutoEq profil alkalmazása: Zéró Dupla-Preamp + Limiter védelem + save_presets (HTML L13201–13285)", async () => {
    const apo = [
      "Preamp: -6.2 dB",
      "Filter 1: ON PK Fc 65 Hz Gain 5.8 dB Q 1.41",
      "Filter 2: ON PK Fc 120 Hz Gain -8.5 dB Q 4.20",
      "Filter 3: ON HSC Fc 10000 Hz Gain 3.0 dB Q 0.71",
    ].join("\n");

    const parsed = parseImportText(apo, sharedImportParser);
    const out = await applyImportedConfig(parsed, {
      resetOtherModules: false,
      kind: "autoeq",
      presetName: "Sennheiser HD 600 (oratory1990)",
    });

    expect(out.ok).toBe(true);
    // Zéró Dupla-Preamp: pontosan -6.2 dB marad, nem von le még egyszer!
    expect(out.finalPreamp).toBe(-6.2);
    expect(out.preampSource).toBe("factory");
    expect(out.limiterArmed).toBe(true);

    // Online AutoEq-nál resetOtherModules=false -> nem küld crossfeed/bass/mono/autogain 0-t
    expect(sentMessages.some((m) => m.type === "set_module_crossfeed")).toBe(false);
    expect(sentMessages).toContainEqual({ type: "set_module_eq", val: 1 });
    expect(sentMessages).toContainEqual({ type: "set_module_limiter", val: 1 });
    expect(sentMessages).toContainEqual({ type: "set_eq_mode", val: 0 });

    const lim = sentMessages.find((m) => m.type === "set_limiter") as Record<string, unknown>;
    expect(lim.threshold).toBe(-1.0);
    expect(lim.oversampling).toBe(22);
    expect(lim.boost).toBe(0);

    const eqMsg = sentMessages.find((m) => m.type === "set_eq") as Record<string, unknown>;
    expect(eqMsg.preamp).toBe(-6.2);
    expect(eqMsg.split).toBe(0);
    expect((eqMsg.bands as unknown[]).length).toBe(3);

    const saveMsg = sentMessages.find((m) => m.type === "save_presets") as { data: string };
    const savedDoc = JSON.parse(saveMsg.data);
    expect(savedDoc.active).toBe("Sennheiser HD 600 (oratory1990)");
    expect(savedDoc.presets["Sennheiser HD 600 (oratory1990)"].kind).toBe("autoeq");
    expect(savedDoc.presets["Sennheiser HD 600 (oratory1990)"].preamp).toBe(-6.2);
  });

  it("2. Kézi APO import Delay-jel és hiányzó Preamp-pel: auto-guard preamp + outstage BE + modul-reset (L13225–13239)", async () => {
    const apo = [
      "Delay: 2.5 ms",
      "Filter 1: ON PK Fc 100 Hz Gain 6.0 dB Q 1.0",
    ].join("\n");

    const parsed = parseImportText(apo, sharedImportParser);
    const out = await applyImportedConfig(parsed, {
      resetOtherModules: true,
      kind: "import",
      presetName: "Delay Teszt",
    });

    expect(out.ok).toBe(true);
    expect(out.preampSource).toBe("guard");
    expect(out.finalPreamp).toBe(-6.5); // -ceil((6.0 + 0.3)*2)/2 = -6.5
    expect(sentMessages).toContainEqual({ type: "set_module_crossfeed", val: 0 });
    expect(sentMessages).toContainEqual({ type: "set_module_outstage", val: 1 });
    const osMsg = sentMessages.find((m) => m.type === "set_outstage") as Record<string, unknown>;
    expect(osMsg.delayL).toBe(2.5);
    expect(osMsg.delayR).toBe(2.5);

    const saveMsg = sentMessages.find((m) => m.type === "save_presets") as { data: string };
    const doc = JSON.parse(saveMsg.data);
    expect(doc.presets["Delay Teszt"].delayLMs).toBe(2.5);
    expect(doc.presets["Delay Teszt"].delayRMs).toBe(2.5);
  });

  it("3. Split L/R import (`Channel: L` / `Channel: R`, L13198, L12081)", async () => {
    const apo = [
      "Preamp: -3.0 dB",
      "Channel: L",
      "Filter 1: ON PK Fc 80 Hz Gain -4.0 dB Q 2.0",
      "Channel: R",
      "Filter 1: ON PK Fc 90 Hz Gain -2.0 dB Q 2.5",
    ].join("\n");

    const parsed = parseImportText(apo, sharedImportParser);
    const out = await applyImportedConfig(parsed, {
      resetOtherModules: true,
      kind: "import",
      presetName: "Split LR",
    });

    expect(out.ok).toBe(true);
    const eqMsg = sentMessages.find((m) => m.type === "set_eq") as Record<string, unknown>;
    expect(eqMsg.split).toBe(1);
    expect((eqMsg.bands as Array<{ freq: number }>)[0]?.freq).toBe(80);
    expect((eqMsg.bandsR as Array<{ freq: number }>)[0]?.freq).toBe(90);
  });

  it("4. IR-hivatkozású APO import (`Convolution: room.wav`): AEIR bináris keret + Convolver BE / EQ KI", async () => {
    const cache = new Map<string, File>();
    cache.set("room.wav", makeTinyWavFile("room.wav"));
    const parsed = parseImportText("Convolution: room.wav\n", sharedImportParser);

    const out = await applyImportedConfig(parsed, {
      resetOtherModules: true,
      kind: "import",
      presetName: "IR Import",
      fileCache: cache,
    });

    expect(out.ok).toBe(true);
    expect(out.irLoaded).toBe(true);
    expect(sentBinaries.length).toBe(1);
    // AEIR magic: 0x41, 0x45, 0x49, 0x52
    expect(Array.from(sentBinaries[0]!.slice(0, 4))).toEqual([0x41, 0x45, 0x49, 0x52]);
    expect(sentMessages).toContainEqual({ type: "set_module_convolver", val: 1 });
  });

  it("4b. GraphicEQ import: a valódi reduceBands sávjai parametrikus EQ-ként mennek a motorba (L9459–9463)", async () => {
    // Egyetlen +6 dB-es csúcs 1 kHz-en, körülötte 0 dB
    const geq = "GraphicEQ: 20 0; 200 0; 500 0; 800 3; 1000 6; 1250 3; 2000 0; 5000 0; 20000 0\n";

    const parsed = parseImportText(geq, sharedImportParser);

    expect(parsed.bandsL.length).toBeGreaterThan(0);
    expect(parsed.eqSplit).toBe(false);
    const first = parsed.bandsL[0]!;
    expect(first.type).toBe(1); // peaking
    expect(first.freq).toBe(1000);
    expect(first.gain).toBeCloseTo(6, 5);

    const out = await applyImportedConfig(parsed, {
      resetOtherModules: true,
      kind: "import",
      presetName: "GraphicEQ Teszt",
    });
    expect(out.ok).toBe(true);
    const eqMsg = sentMessages.find((m) => m.type === "set_eq") as Record<string, unknown>;
    const sent = eqMsg.bands as Array<{ freq: number; gain: number }>;
    expect(sent.length).toBe(parsed.bandsL.length);
    expect(sent[0]?.freq).toBe(1000);
  });

  it("4c. HP/LP meredekség: 24/48 dB BWC módban megy a motorba, a 18 dB megnevezve kimarad, a helyi görbe egyezik", async () => {
    const apo = [
      "Filter 1: ON HP 24 dB Fc 100 Hz",
      "Filter 2: ON LP 48 dB Fc 500 Hz",
      "Filter 3: ON HP 12 dB Fc 30 Hz",
      "Filter 4: ON HP 18 dB Fc 40 Hz",
    ].join("\n");
    const parsed = parseImportText(apo, sharedImportParser);

    expect(parsed.bandsL.map((b) => [b.type, b.mode, b.slope, b.q])).toEqual([
      [2, 2, 1, 0],
      [4, 2, 3, 0],
      [2, 6, 0, 0.7071],
    ]);
    expect(parsed.skipped).toEqual([
      expect.objectContaining({ line: "Filter 4: ON HP 18 dB Fc 40 Hz", code: "passSlope", params: { db: 18 } }),
    ]);
    // Fordított ok (a felület ezt mutatja), és ha nincs kód, a parser szövege. A szótár a valódi gui_i18n.js.
    const fs = require("node:fs") as typeof import("node:fs");
    const vm = require("node:vm") as typeof import("node:vm");
    const sandbox = { window: {} as Record<string, unknown> };
    vm.runInNewContext(fs.readFileSync(require.resolve("../../gui_i18n.js"), "utf8"), sandbox);
    window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
    const tr =(k: string, p?: Record<string, string | number>) => translate("en", k, p);
    expect(skippedReasonText(parsed.skipped[0]!, tr)).toContain("18 dB/oct");
    expect(skippedReasonText({ line: "x", reason: "magyar ok" }, tr)).toBe("magyar ok");

    // A helyi görbe (motorválasz előtti tartalék és az automatikus preamp alapja) a motor rendjét követi
    const c = compileBands([parsed.bandsL[0]!], 48000);
    const d24 = evalCompiledAt(c, 25, 48000).magDb - evalCompiledAt(c, 12.5, 48000).magDb;
    expect(d24).toBeGreaterThan(23.5);
    expect(d24).toBeLessThan(24.5);
    expect(evalCompiledAt(c, 100, 48000).magDb).toBeCloseTo(-3.01, 1);
    const c48 = compileBands([parsed.bandsL[1]!], 48000);
    const d48 = evalCompiledAt(c48, 2000, 48000).magDb - evalCompiledAt(c48, 1000, 48000).magDb;
    expect(d48).toBeLessThan(-47.5);
    expect(d48).toBeGreaterThan(-49.5);
    // APO módban a slope hatástalan a motorban; a helyi görbén is (régi import: mode 6 + slope 3 = 12 dB/okt)
    const cApo = compileBands([{ type: 2, mode: 6, slope: 3, freq: 100, gain: 0, q: 0.7071, width: 4 }], 48000);
    const dApo = evalCompiledAt(cApo, 25, 48000).magDb - evalCompiledAt(cApo, 12.5, 48000).magDb;
    expect(dApo).toBeGreaterThan(11.5);
    expect(dApo).toBeLessThan(12.5);

    const out = await applyImportedConfig(parsed, { resetOtherModules: true, kind: "import", presetName: "Meredekseg" });
    expect(out.ok).toBe(true);
    const eqMsg = sentMessages.find((m) => m.type === "set_eq") as Record<string, unknown>;
    const sent = eqMsg.bands as Array<{ type: number; mode: number; slope: number; q: number }>;
    expect(sent.map((b) => [b.mode, b.slope, b.q])).toEqual([
      [2, 1, 0],
      [2, 3, 0],
      [6, 0, 0.7071],
    ]);
  });

  it("5. F-063 régi hiba elkerülése: kalibráció megmarad mikrofonváltáskor (valódi parseMicCalibration)", () => {
    const calTxt = "20 -1.2\n100 0.0\n1000 0.5\n10000 2.1\n20000 -0.8\n";
    const parsedCal = sharedImportParser.parseMicCalibration(calTxt, "umik1_90deg.txt");
    expect(parsedCal.ok).toBe(true);
    expect(parsedCal.calAngle).toBe(90);

    useToolsStore.getState().selectRoomMic("mic-A");
    useToolsStore.getState().setRoomCal({ fileName: "umik1_90deg.txt", parsed: parsedCal });
    expect(useToolsStore.getState().room.cal?.fileName).toBe("umik1_90deg.txt");

    // Váltás új mikrofonra -> a kalibráció NEM vész el és mentődik az új kulcs alá is!
    useToolsStore.getState().selectRoomMic("mic-B");
    expect(useToolsStore.getState().room.cal?.fileName).toBe("umik1_90deg.txt");
    expect(localStorage.getItem("aq_mic_cal_mic-B")).toContain("umik1_90deg.txt");
  });

  it("6–11. Szobakorrekció WS műveletek: level_check, start_measurement, delete_point, recompute, apply, save profile", async () => {
    vi.useFakeTimers();
    const calTxt = "20 -1.0\n1000 0.0\n20000 1.0\n";
    const parsedCal = sharedImportParser.parseMicCalibration(calTxt, "umik.cal");
    useToolsStore.getState().selectRoomMic("alsa_mic_1");
    useToolsStore.getState().setRoomCal({ fileName: "umik.cal", parsed: parsedCal });

    // Szintellenőrzés (-40..-6 dBFS tartomány clamp)
    useToolsStore.getState().setRoomLevelDb(-2); // clamp -> -6
    expect(useToolsStore.getState().room.levelDb).toBe(-6);
    useToolsStore.getState().setRoomLevelDb(-20);
    useToolsStore.getState().startLevelCheck();
    expect(sentMessages.at(-1)).toEqual({
      type: "start_level_check",
      input_device: "alsa_mic_1",
      level_db: -20,
      channel: "both",
    });

    // Mérés indítása cal_points-szal
    useToolsStore.getState().startMeasurement();
    expect(sentMessages.at(-1)).toEqual({
      type: "start_measurement",
      channel: "both",
      level_db: -20,
      duration: 3.0,
      keep_ir: true,
      target: "room_balanced",
      target_bass_db: 4.0,
      target_treble_db: -3.0,
      target_knee_hz: 160,
      smoothing: "var",
      append: false,
      input_device: "alsa_mic_1",
      cal_points: [
        { freq: 20, db: -1.0 },
        { freq: 1000, db: 0.0 },
        { freq: 20000, db: 1.0 },
      ],
    });

    // Eredmény fogadása a motorból
    useToolsStore.getState().ingestServerMessage(SAMPLE_MEASUREMENT);
    // F3: a dialógus nem lép tovább (3 lépés); az eredmény a Mérés nézetbe kerül, a „frissítve” időponttal
    expect(useToolsStore.getState().room.step).toBe(1);
    expect(useToolsStore.getState().room.result).not.toBeNull();
    expect(typeof useToolsStore.getState().room.resultAt).toBe("number");

    // Pont törlése (measurement_delete_point)
    useToolsStore.getState().deleteMeasurementPoint(2);
    expect(sentMessages.at(-1)).toEqual({
      type: "measurement_delete_point",
      point_id: 2,
      target: "room_balanced",
      target_bass_db: 4.0,
      target_treble_db: -3.0,
      target_knee_hz: 160,
      smoothing: "var",
    });

    // Recompute: target + bass + treble + smoothing (80 ms debounce), headroom NEM küld recompute-ot!
    sentMessages.length = 0;
    useToolsStore.getState().updateRoomTune({ headroomDb: -6.0 }, false);
    vi.advanceTimersByTime(120);
    expect(sentMessages.length).toBe(0);

    useToolsStore.getState().updateRoomTune({ bassDb: 5.5, trebleDb: -2.0, smoothing: 6 }, true);
    vi.advanceTimersByTime(100);
    expect(sentMessages.at(-1)).toEqual({
      type: "measurement_recompute",
      target: "room_balanced",
      target_bass_db: 5.5,
      target_treble_db: -2.0,
      target_knee_hz: 160,
      smoothing: 6,
    });

    // Preamp számítás: split módban van +2.5 dB kiemelés -> -(2.5 + 6.0) = -8.5 dB; common módban csak vágás -> 0.0 dB
    const splitPreamp = computeRoomPreampDb(SAMPLE_MEASUREMENT, "split", -6.0);
    const commonPreamp = computeRoomPreampDb(SAMPLE_MEASUREMENT, "common", -6.0);
    expect(commonPreamp).toBe(0.0);
    expect(splitPreamp).toBeLessThan(-6.0);

    // apply_measurement (split=true) + negatív preampnál limiter BE! A limiter megelőzi az alkalmazást, mert a
    // motor az apply_measurement után teljes állapotot küld, és annak már a bekapcsolt limitert kell mutatnia.
    sentMessages.length = 0;
    useToolsStore.getState().applyRoomCorrection(splitPreamp);
    expect(sentMessages[0]).toEqual({ type: "set_module_limiter", val: 1 });
    expect(sentMessages[1]).toEqual({
      type: "apply_measurement",
      channel: "both",
      delay_ms: 0,
      invert: false,
      preamp_db: splitPreamp,
      split: true,
      bands: SAMPLE_MEASUREMENT.bands_left,
      bands_r: SAMPLE_MEASUREMENT.bands_right,
    });

    // Mentés profilként (kind: "room")
    sentMessages.length = 0;
    const savedName = saveCurrentRoomAsProfile("Nappali szobakorrekció");
    expect(savedName).toBe("Nappali szobakorrekció");
    const saveMsg = sentMessages.at(-1) as { type: string; data: string };
    expect(saveMsg.type).toBe("save_presets");
    expect(JSON.parse(saveMsg.data).presets["Nappali szobakorrekció"].kind).toBe("room");

    vi.useRealTimers();
  });

  it("12. set_auto_profile_config (F-069)", () => {
    const cfg = {
      enabled: true,
      mappings: {
        headphones: "HD 600",
        speakers: "Nappali szobakorrekció",
        usb_dac: "Topping DAC",
      },
    };
    useToolsStore.getState().saveAutoProfileConfig(cfg);
    expect(sentMessages.at(-1)).toEqual({
      type: "set_auto_profile_config",
      config: cfg,
    });
    expect(JSON.parse(localStorage.getItem("aq_auto_profile_cfg")!)).toEqual(cfg);
  });

  it("13. Burn-in 10 modul mentés/bypass és megszakadt futás helyreállítása (F-068)", () => {
    useDspStore.setState((prev) => ({
      modules: { ...prev.modules, eq: true, bass: true, limiter: true, outstage: true },
    }));

    // Szimuláljuk a megszakadt futás utáni localStorage állapotot (eq, bass, limiter volt bekapcsolva)
    const saved: Record<string, boolean> = {};
    for (const m of BURN_IN_MODULES) {
      saved[m] = m === "eq" || m === "bass" || m === "limiter";
    }
    localStorage.setItem(BURN_IN_SAVED_KEY, JSON.stringify(saved));

    useToolsStore.getState().recoverInterruptedBurnIn();

    // Pontosan a 3 korábban aktív modul áll vissza, a kulcs törlődik
    expect(sentMessages).toEqual([
      { type: "set_module_eq", val: 1 },
      { type: "set_module_limiter", val: 1 },
      { type: "set_module_bass", val: 1 },
    ]);
    expect(localStorage.getItem(BURN_IN_SAVED_KEY)).toBeNull();
  });

  it("14. Burn-in indítás (mind a 10 modul bypass, outstage érintetlen) és leállítás/befejezés (visszaállítás)", async () => {
    // Mockolt AudioContext és AudioWorkletNode — nulla valódi hang!
    const postedToWorklet: unknown[] = [];
    let lastPort: {
      onmessage: ((ev: { data: unknown }) => void) | null;
      postMessage: (m: unknown) => void;
    } | null = null;

    class MockAudioContext {
      sampleRate = 48000;
      state = "running";
      destination = {};
      audioWorklet = { addModule: vi.fn(async () => {}) };
      resume = vi.fn(async () => {});
      close = vi.fn(async () => {});
    }

    class MockAudioWorkletNode {
      port = {
        onmessage: null as ((ev: { data: unknown }) => void) | null,
        postMessage: (m: unknown) => postedToWorklet.push(m),
      };
      constructor() {
        lastPort = this.port;
      }
      connect = vi.fn();
      disconnect = vi.fn();
    }

    const origCtx = (globalThis as Record<string, unknown>).AudioContext;
    const origWorklet = (globalThis as Record<string, unknown>).AudioWorkletNode;
    (globalThis as Record<string, unknown>).AudioContext = MockAudioContext;
    (globalThis as Record<string, unknown>).AudioWorkletNode = MockAudioWorkletNode;
    if (typeof window !== "undefined") {
      (window as unknown as Record<string, unknown>).AudioContext = MockAudioContext;
    }

    try {
      useDspStore.setState((prev) => ({
        modules: {
          ...prev.modules,
          eq: true,
          convolver: true,
          autogain: true,
          outstage: true,
          bass: false,
        },
      }));
      sentMessages.length = 0;

      // Indítás -> mind a 10 modul set_module_* : 0, outstage érintetlen, localStorage mentve
      await useToolsStore.getState().startBurnIn();
      expect(useToolsStore.getState().burnIn.running).toBe(true);
      for (const mod of BURN_IN_MODULES) {
        expect(sentMessages).toContainEqual({ type: `set_module_${mod}`, val: 0 });
      }
      expect(sentMessages.some((m) => (m as { type: string }).type === "set_module_outstage")).toBe(false);
      expect(localStorage.getItem(BURN_IN_SAVED_KEY)).not.toBeNull();

      // Leállítás -> { type: "stop" } a workletnek (10 s fade)
      sentMessages.length = 0;
      useToolsStore.getState().stopBurnIn();
      expect(useToolsStore.getState().burnIn.stopping).toBe(true);
      expect(postedToWorklet).toContainEqual({ type: "stop" });

      // Worklet "done" jelzése -> a 3 korábban aktív modul visszaáll, kulcs törlődik
      lastPort?.onmessage?.({ data: { type: "done" } });
      expect(useToolsStore.getState().burnIn.running).toBe(false);
      expect(sentMessages).toEqual([
        { type: "set_module_eq", val: 1 },
        { type: "set_module_convolver", val: 1 },
        { type: "set_module_autogain", val: 1 },
      ]);
      expect(localStorage.getItem(BURN_IN_SAVED_KEY)).toBeNull();
    } finally {
      (globalThis as Record<string, unknown>).AudioContext = origCtx;
      (globalThis as Record<string, unknown>).AudioWorkletNode = origWorklet;
      if (typeof window !== "undefined") {
        (window as unknown as Record<string, unknown>).AudioContext = origCtx;
      }
    }
  });
});
