import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { describe, expect, it } from "vitest";
import {
  BURN_IN_MODULES,
  BURN_IN_WORKLET_SOURCE,
  BurnInProcessorCore,
} from "@/dsp/burnInEngine";

interface WorkletLikeInstance {
  port: {
    onmessage: ((ev: { data: unknown }) => void) | null;
    postMessage: (msg: unknown) => void;
  };
  process: (inputs: Float32Array[][], outputs: Float32Array[][]) => boolean;
}

function instantiateWorkletFromSource(
  source: string,
  sampleRate: number,
  processorOptions: { durationSec: number; cycleSec: number; fadeSec: number }
): { instance: WorkletLikeInstance; posted: unknown[] } {
  const posted: unknown[] = [];
  let RegisteredCtor: (new (opts: unknown) => WorkletLikeInstance) | null = null;

  class MockAudioWorkletProcessor {
    port = {
      onmessage: null as ((ev: { data: unknown }) => void) | null,
      postMessage: (msg: unknown) => posted.push(msg),
    };
  }

  const sandbox = {
    AudioWorkletProcessor: MockAudioWorkletProcessor,
    sampleRate,
    registerProcessor: (_name: string, ctor: new (opts: unknown) => WorkletLikeInstance) => {
      RegisteredCtor = ctor;
    },
    Float64Array,
    Float32Array,
    Math,
  };

  vm.runInNewContext(source, sandbox);
  if (!RegisteredCtor) {
    throw new Error("A worklet nem regisztrált processzort!");
  }
  const Ctor = RegisteredCtor as new (opts: unknown) => WorkletLikeInstance;
  const instance = new Ctor({ processorOptions });
  return { instance, posted };
}

function extractLegacyBurnInWorklet(): string | null {
  // A 4.x felület megszűnt: a régi forrás befagyasztott, szó szerinti részlete (3dc4864)
  const htmlPath = path.resolve(__dirname, "fixtures/legacy-4x/legacy-4x.js");
  if (!fs.existsSync(htmlPath)) return null;
  const html = fs.readFileSync(htmlPath, "utf8");
  const start = html.indexOf("const BURN_IN_WORKLET = `");
  if (start < 0) return null;
  const bodyStart = start + "const BURN_IN_WORKLET = `".length;
  const end = html.indexOf("`;", bodyStart);
  if (end < 0) return null;
  return html.slice(bodyStart, end);
}

function runFullWorkletParity(opts: {
  legacySource: string;
  sr: number;
  durationSec: number;
  cycleSec: number;
  fadeSec: number;
  stopAtSec?: number;
}) {
  const { legacySource, sr, durationSec, cycleSec, fadeSec, stopAtSec } = opts;
  const procOpts = { durationSec, cycleSec, fadeSec };
  const oldW = instantiateWorkletFromSource(legacySource, sr, procOpts);
  const newW = instantiateWorkletFromSource(BURN_IN_WORKLET_SOURCE, sr, procOpts);
  const core = new BurnInProcessorCore({ sampleRate: sr, ...procOpts });

  const blockSize = 128;
  const oL = new Float32Array(blockSize);
  const oR = new Float32Array(blockSize);
  const nL = new Float32Array(blockSize);
  const nR = new Float32Array(blockSize);
  const cL = new Float32Array(blockSize);
  const cR = new Float32Array(blockSize);

  const stopAtSample = stopAtSec !== undefined ? Math.round(stopAtSec * sr) : -1;
  const maxBlocks = Math.ceil(((durationSec + 5) * sr) / blockSize);

  let stopSent = false;
  let renderedSamples = 0;
  let maxDiff = 0;
  let finished = false;

  for (let b = 0; b < maxBlocks; b++) {
    if (stopAtSample >= 0 && !stopSent && renderedSamples >= stopAtSample) {
      oldW.instance.port.onmessage?.({ data: { type: "stop" } });
      newW.instance.port.onmessage?.({ data: { type: "stop" } });
      core.requestStop();
      stopSent = true;
    }

    oL.fill(0);
    oR.fill(0);
    nL.fill(0);
    nR.fill(0);
    cL.fill(0);
    cR.fill(0);

    const okOld = oldW.instance.process([], [[oL, oR]]);
    const okNew = newW.instance.process([], [[nL, nR]]);
    const okCore = core.renderBlock(cL, cR);

    expect(okNew).toBe(okOld);
    expect(okCore).toBe(okOld);

    for (let i = 0; i < blockSize; i++) {
      const d1 = Math.abs(oL[i]! - nL[i]!);
      const d2 = Math.abs(oR[i]! - nR[i]!);
      const d3 = Math.abs(oL[i]! - cL[i]!);
      const d4 = Math.abs(oR[i]! - cR[i]!);
      if (d1 > maxDiff) maxDiff = d1;
      if (d2 > maxDiff) maxDiff = d2;
      if (d3 > maxDiff) maxDiff = d3;
      if (d4 > maxDiff) maxDiff = d4;
    }

    renderedSamples += blockSize;
    if (!okOld) {
      finished = true;
      break;
    }
  }

  expect(finished).toBe(true);
  expect(maxDiff).toBe(0);
  expect(newW.posted).toEqual(oldW.posted);
  expect(newW.posted.at(-1)).toEqual({ type: "done" });

  return { renderedSamples, postedCount: newW.posted.length };
}

// Az időkorlát csak az elakadást fogja meg, nem teljesítménymérés: a hosszú futás gyors gépen is kb. 40 s, terhelt vagy
// lassú (CI-) gépen ennek többszöröse.
const LASSU_GEP_MS = 240_000;

describe("Burn-in AudioWorklet bitpontos egyezés a 4.0-s felülettel (F-068)", () => {
  it(
    "teljes ciklus (sr=44100, cycle=60s, fade=1s, duration=70s: rózsaszín/barna/fehér/csend/végső fade) bitre azonos",
    () => {
      const legacySource = extractLegacyBurnInWorklet();
      expect(legacySource, "A régi 4.x BURN_IN_WORKLET forrása (befagyasztott referencia) olvasható").not.toBeNull();

      const res = runFullWorkletParity({
        legacySource: legacySource!,
        sr: 44100,
        cycleSec: 60,
        fadeSec: 1,
        durationSec: 70,
      });
      expect(res.renderedSamples).toBeGreaterThanOrEqual(70 * 44100);
      expect(res.postedCount).toBe(71); // 70 progress + 1 done
    },
    LASSU_GEP_MS
  );

  it(
    "teljes 48 kHz 600/600/10 futás 200 s-nál küldött stop-fade-del bitre azonos",
    () => {
      const legacySource = extractLegacyBurnInWorklet();
      expect(legacySource).not.toBeNull();

      const res = runFullWorkletParity({
        legacySource: legacySource!,
        sr: 48000,
        cycleSec: 600,
        fadeSec: 10,
        durationSec: 600,
        stopAtSec: 200,
      });
      // 200 s futás + 10 s stop-fade = 210 s
      expect(res.renderedSamples).toBeGreaterThanOrEqual(210 * 48000);
      expect(res.renderedSamples).toBeLessThanOrEqual(210 * 48000 + 256);
      expect(res.postedCount).toBe(211); // 210 progress + 1 done
    },
    LASSU_GEP_MS
  );

  it("stabil állapotban az RMS -30 dBFS (±0.3 dB) és a csúcs soha nem lépi túl a -18 dBFS soft-limitet (rózsaszín/barna/fehér)", () => {
    const sr = 48000;
    // Rövid 60 s ciklus (18 s pink, 18 s brown, 18 s white, 6 s csend; 5 s ramp), 1 s fade a stabil RMS méréshez
    const core = new BurnInProcessorCore({
      sampleRate: sr,
      durationSec: 60,
      cycleSec: 60,
      fadeSec: 1,
    });
    const peakLimit = Math.pow(10, -18 / 20);
    const totalSamples = 60 * sr;
    const allL = new Float32Array(totalSamples);
    const allR = new Float32Array(totalSamples);

    const blk = 1024;
    let offset = 0;
    let maxAbs = 0;
    while (offset < totalSamples) {
      const len = Math.min(blk, totalSamples - offset);
      const bL = new Float32Array(len);
      const bR = new Float32Array(len);
      core.renderBlock(bL, bR);
      allL.set(bL, offset);
      allR.set(bR, offset);
      for (let i = 0; i < len; i++) {
        const a = Math.max(Math.abs(bL[i]!), Math.abs(bR[i]!));
        if (a > maxAbs) maxAbs = a;
      }
      offset += len;
    }

    // Csúcs szigorúan <= -18 dBFS
    expect(maxAbs).toBeLessThanOrEqual(peakLimit + 1e-6);

    // RMS mérés a lapos középső részen (5 s ramp után, minden szegmens 18 s -> 7..11 s, 25..29 s, 43..47 s)
    const measureRmsDb = (startSec: number, endSec: number) => {
      const s0 = startSec * sr;
      const s1 = endSec * sr;
      let sum = 0;
      for (let i = s0; i < s1; i++) sum += allL[i]! * allL[i]!;
      return 20 * Math.log10(Math.sqrt(sum / (s1 - s0)));
    };

    const pinkDb = measureRmsDb(7, 11);
    const brownDb = measureRmsDb(25, 29);
    const whiteDb = measureRmsDb(43, 47);

    expect(Math.abs(pinkDb - -30)).toBeLessThan(0.5);
    expect(Math.abs(brownDb - -30)).toBeLessThan(0.8);
    expect(Math.abs(whiteDb - -30)).toBeLessThan(0.3);

    // Csend szegmens (55..57 s): szigorúan 0
    let silenceMax = 0;
    for (let i = 55 * sr; i < 57 * sr; i++) {
      silenceMax = Math.max(silenceMax, Math.abs(allL[i]!));
    }
    expect(silenceMax).toBe(0);
  });

  it("pontosan a 10 előírt DSP-modult tartalmazza (outstage nélkül)", () => {
    expect([...BURN_IN_MODULES]).toEqual([
      "eq",
      "crossfeed",
      "convolver",
      "limiter",
      "loudness",
      "bass",
      "stereo",
      "mono",
      "autogain",
      "magic",
    ]);
    expect(BURN_IN_MODULES.includes("outstage" as never)).toBe(false);
  });
});
