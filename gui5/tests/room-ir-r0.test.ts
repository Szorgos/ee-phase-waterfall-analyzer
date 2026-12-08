import { beforeEach, describe, expect, it, vi } from "vitest";
import type { ClientMessage, MeasurementResponseMessage } from "@/ws/protocol";

const sentMessages: ClientMessage[] = [];

vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sentMessages.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
  switchToClassicUi: () => {},
}));

const downloads: { name: string; kind: "text" | "binary"; text?: string; bytes?: Uint8Array }[] = [];
vi.mock("@/dsp/presets", async (orig) => {
  const real = await orig<typeof import("@/dsp/presets")>();
  return {
    ...real,
    triggerTextDownload: (name: string, text: string) => downloads.push({ name, kind: "text", text }),
  };
});
vi.mock("@/dsp/roomIrExport", async (orig) => {
  const real = await orig<typeof import("@/dsp/roomIrExport")>();
  return {
    ...real,
    triggerBinaryDownload: (name: string, bytes: Uint8Array) => downloads.push({ name, kind: "binary", bytes }),
  };
});

import {
  buildAeirFrame,
  computeIrContentId,
  decodeWavBuffer,
  encodeFloatWav,
  parseAeirFrame,
  type DecodedIr,
} from "@/dsp/irBinary";
import { buildResponseText, measExportStem, parseMeasIrTag } from "@/dsp/roomIrExport";
import { useDspStore } from "@/store/dspStore";
import { ROOM_REVERB_SWEEP_SEC, ROOM_REVERB_TAIL_SEC, useToolsStore } from "@/store/toolsStore";

function toArrayBuffer(u8: Uint8Array): ArrayBuffer {
  return u8.buffer.slice(u8.byteOffset, u8.byteOffset + u8.byteLength) as ArrayBuffer;
}

function measIr(name: string): DecodedIr {
  const a = new Float32Array(4800);
  for (let i = 0; i < a.length; i++) a[i] = Math.sin(i * 0.37) * Math.exp(-i / 900) * (i === 480 ? 4 : 1);
  return { name, sr: 48000, channels: [a], frames: a.length };
}

describe("R0: a mért IR bináris kerete és exportjai", () => {
  it("a tartalom-azonosító bitre egyezik a motor C++ portjával (test_room [15])", () => {
    expect(computeIrContentId(48000, [new Float32Array([0.5, -0.25, 0.001, 0, 1])])).toBe("9d53631ed5a2b3a8");
    expect(computeIrContentId(44100, [new Float32Array([0.5, -0.25]), new Float32Array([1, 2])])).toBe(
      "78be3023780bd0d7"
    );
  });

  it("AEIR keret: build → parse bitazonos (mono és sztereó), a hibás keretet elveti", () => {
    const mono = measIr("aqmeas:3:left");
    const back = parseAeirFrame(toArrayBuffer(buildAeirFrame(mono)));
    expect(back).not.toBeNull();
    expect(back!.name).toBe("aqmeas:3:left");
    expect(back!.sr).toBe(48000);
    expect(back!.frames).toBe(4800);
    expect(Buffer.from(back!.channels[0]!.buffer).equals(Buffer.from(mono.channels[0]!.buffer))).toBe(true);

    const st: DecodedIr = {
      name: "x",
      sr: 44100,
      channels: [new Float32Array([1, -1, 0.5]), new Float32Array([0.25, 0, -0.75])],
      frames: 3,
    };
    const st2 = parseAeirFrame(toArrayBuffer(buildAeirFrame(st)))!;
    expect(Array.from(st2.channels[1]!)).toEqual([0.25, 0, -0.75]);

    const bad = buildAeirFrame(mono);
    bad[0] = 0x58; // "XEIR"
    expect(parseAeirFrame(toArrayBuffer(bad))).toBeNull();
    expect(parseAeirFrame(new ArrayBuffer(10))).toBeNull();
    // csonka keret (kevesebb minta, mint a fejléc szerint)
    expect(parseAeirFrame(toArrayBuffer(buildAeirFrame(mono).slice(0, 200)))).toBeNull();
  });

  it("32 bites lebegőpontos WAV: encode → a meglévő WAV-olvasó bitre ugyanazt adja vissza", () => {
    const ir = measIr("aqmeas:1:right");
    const wav = encodeFloatWav(ir);
    const dec = decodeWavBuffer(toArrayBuffer(wav), "x.wav");
    expect(dec).not.toBeNull();
    expect(dec!.sr).toBe(48000);
    expect(dec!.frames).toBe(4800);
    expect(dec!.channels.length).toBe(1);
    expect(Buffer.from(dec!.channels[0]!.buffer).equals(Buffer.from(ir.channels[0]!.buffer))).toBe(true);
  });

  it("frekvenciamenet-szöveg: `*` megjegyzés-fejléc, soronként `Hz dB fázis`", () => {
    const msg: MeasurementResponseMessage = {
      type: "measurement_response",
      point_id: 2,
      channel: "left",
      sr: 48000,
      delay_ms: 3.25,
      f: [20, 1000.123456],
      db: [-3.14159, 0],
      ph: [-179.996, 12.345],
      ph_unwrap: [-179.996, -347.655],
    };
    const text = buildResponseText(msg, ["Első sor\nmásodik", "Freq(Hz) SPL(dB) Phase(degrees)"]);
    expect(text).toBe(
      "* Első sor második\n* Freq(Hz) SPL(dB) Phase(degrees)\n20.000 -3.142 -180.00\n1000.123 0.000 12.35\n"
    );
  });

  it("a keret névmezője: csak `aqmeas:<pont>:<csatorna>` fogadható el", () => {
    expect(parseMeasIrTag("aqmeas:12:right")).toEqual({ pointId: 12, channel: "right" });
    expect(parseMeasIrTag("aqmeas:1:mono")).toEqual({ pointId: 1, channel: "mono" });
    expect(parseMeasIrTag("aqmeas:1:both")).toBeNull();
    expect(parseMeasIrTag("room.wav")).toBeNull();
    expect(measExportStem(4, "left")).toBe("aqulify_room_p4_left");
  });
});

describe("R0: a szobamérés IR-műveletei a tárolóban", () => {
  beforeEach(() => {
    sentMessages.length = 0;
    downloads.length = 0;
    useToolsStore.setState((prev) => ({
      room: {
        ...prev.room,
        channel: "both",
        reverbMode: false,
        irBusy: null,
        irError: null,
        irSaved: {},
        irDroppedPointId: null,
        measureError: null,
      },
    }));
    useDspStore.setState((prev) => ({
      presetsDoc: { ...prev.presetsDoc, presets: {} },
      modules: { ...prev.modules, convolver: false },
    }));
  });

  it("a mérés mindig megtartja az IR-t; „zengés” módban hosszabb a mérőjel és a lecsengés", () => {
    useToolsStore.getState().startMeasurement();
    const base = sentMessages.at(-1) as Record<string, unknown>;
    expect(base.keep_ir).toBe(true);
    expect(base.duration).toBe(3.0);
    expect("tail_sec" in base).toBe(false);

    useToolsStore.getState().setRoomReverbMode(true);
    useToolsStore.getState().startMeasurement();
    const rev = sentMessages.at(-1) as Record<string, unknown>;
    expect(rev.duration).toBe(ROOM_REVERB_SWEEP_SEC);
    expect(rev.tail_sec).toBe(ROOM_REVERB_TAIL_SEC);
    expect(rev.keep_ir).toBe(true);
  });

  it("mentés → IR-profil a lefordított névvel; „Betöltés” a profilt kiválasztja; a második betöltés nem ment újra", () => {
    const st = useToolsStore.getState();
    st.runMeasurementIrOp(5, "left", "load", 2);
    const req = sentMessages.at(-1) as Record<string, unknown>;
    expect(req.type).toBe("measurement_ir_save");
    expect(req.point_id).toBe(5);
    expect(req.channel).toBe("left");
    expect(typeof req.name).toBe("string");
    expect(useToolsStore.getState().room.irBusy).toBe("5:left:load");

    // amíg fut, újabb művelet nem indul
    st.runMeasurementIrOp(5, "right", "save");
    expect(sentMessages.length).toBe(1);

    useToolsStore.getState().ingestServerMessage({
      type: "measurement_ir_saved",
      point_id: 5,
      channel: "left",
      id: "0123456789abcdef",
      sr: 48000,
      frames: 96000,
      existed: false,
    });
    const room = useToolsStore.getState().room;
    expect(room.irBusy).toBeNull();
    const profile = room.irSaved["5:left"];
    expect(profile).toBeTruthy();
    const dsp = useDspStore.getState();
    expect(dsp.presetsDoc.presets[profile!]?.kind).toBe("ir");
    expect(dsp.presetsDoc.presets[profile!]?.ir?.id).toBe("0123456789abcdef");
    expect(dsp.presetsDoc.active).toBe(profile);
    // a konvolver bekapcsolása az ir_select ELŐTT megy ki (a motor ir_select utáni állapota már bekapcsoltat mutat)
    const types = sentMessages.map((m) => (m as { type: string }).type);
    expect(types.indexOf("set_module_convolver")).toBeGreaterThanOrEqual(0);
    expect(types.indexOf("set_module_convolver")).toBeLessThan(types.indexOf("ir_select"));
    expect(dsp.modules.convolver).toBe(true);

    const before = sentMessages.length;
    useToolsStore.getState().runMeasurementIrOp(5, "left", "load", 2);
    expect(sentMessages.slice(before).some((m) => (m as { type: string }).type === "measurement_ir_save")).toBe(
      false
    );
  });

  it("az IR-hiba a gomb mellé kerül, a mérés hibája (measureError) érintetlen", () => {
    useToolsStore.getState().runMeasurementIrOp(9, "right", "wav");
    useToolsStore.getState().ingestServerMessage({
      type: "measurement_error",
      step_id: "ir_get",
      error: "IR_NOT_FOUND",
      point_id: 9,
      channel: "right",
      message: "",
    });
    const room = useToolsStore.getState().room;
    expect(room.irError).toEqual({ key: "9:right", code: "IR_NOT_FOUND" });
    expect(room.irBusy).toBeNull();
    expect(room.measureError).toBeNull();
    // a hiba után érkező (kéretlen) keret nem töltődik le
    useToolsStore.getState().ingestBinary(toArrayBuffer(buildAeirFrame(measIr("aqmeas:9:right"))));
    expect(downloads.length).toBe(0);
  });

  it("WAV-letöltés: csak a kért keret kerül fájlba; frekvenciamenet: szöveges letöltés", () => {
    useToolsStore.getState().ingestBinary(toArrayBuffer(buildAeirFrame(measIr("aqmeas:3:left"))));
    expect(downloads.length).toBe(0);

    useToolsStore.getState().runMeasurementIrOp(3, "left", "wav");
    expect(sentMessages.at(-1)).toEqual({ type: "measurement_ir_get", point_id: 3, channel: "left" });
    useToolsStore.getState().ingestBinary(toArrayBuffer(buildAeirFrame(measIr("aqmeas:3:left"))));
    expect(downloads).toHaveLength(1);
    expect(downloads[0]!.name).toBe("aqulify_room_p3_left.wav");
    expect(downloads[0]!.kind).toBe("binary");
    expect(useToolsStore.getState().room.irBusy).toBeNull();

    useToolsStore.getState().runMeasurementIrOp(3, "left", "txt");
    expect(sentMessages.at(-1)).toEqual({ type: "measurement_response_get", point_id: 3, channel: "left" });
    useToolsStore.getState().ingestServerMessage({
      type: "measurement_response",
      point_id: 3,
      channel: "left",
      sr: 48000,
      delay_ms: 1,
      f: [100],
      db: [0.5],
      ph: [10],
      ph_unwrap: [10],
    });
    expect(downloads).toHaveLength(2);
    expect(downloads[1]!.name).toBe("aqulify_room_p3_left.txt");
    expect(downloads[1]!.text!.trimEnd().split("\n").at(-1)).toBe("100.000 0.500 10.00");
  });

  it("ha egy pont IR-je kiesik (10 pont felett), az eredmény jelzi", () => {
    useToolsStore.getState().ingestServerMessage({
      type: "measurement_result",
      channel: "both",
      snr_db: 40,
      points: [{ id: 2, snr_db: 40, peak_db: -10, has_ir: true }],
      point_count: 1,
      ir_dropped_point_id: 1,
    } as never);
    expect(useToolsStore.getState().room.irDroppedPointId).toBe(1);
  });
});
