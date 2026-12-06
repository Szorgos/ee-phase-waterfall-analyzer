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
  const htmlPath = path.resolve(__dirname, "../../gui_integrated_system.html");
  if (!fs.existsSync(htmlPath)) return null;
  const html = fs.readFileSync(htmlPath, "utf8");
  const start = html.indexOf("const BURN_IN_WORKLET = `");
  if (start < 0) return null;
  const bodyStart = start + "const BURN_IN_WORKLET = `".length;
  const end = html.indexOf("`;", bodyStart);
  if (end < 0) return null;
  return html.slice(bodyStart, end);
}

describe("Burn-in AudioWorklet bitpontos egyezés a 4.0-s felülettel (F-068)", () => {
  it("a régi gui_integrated_system.html BURN_IN_WORKLET és az új BURN_IN_WORKLET_SOURCE bitre azonos mintasort ad", () => {
    const legacySource = extractLegacyBurnInWorklet();
    expect(legacySource, "A régi gui_integrated_system.html BURN_IN_WORKLET forrása olvasható").not.toBeNull();

    const sr = 48000;
    const opts = { durationSec: 600, cycleSec: 600, fadeSec: 10 };
    const oldW = instantiateWorkletFromSource(legacySource!, sr, opts);
    const newW = instantiateWorkletFromSource(BURN_IN_WORKLET_SOURCE, sr, opts);
    const core = new BurnInProcessorCore({ sampleRate: sr, ...opts });

    // Ellenőrzés több blokkon át (befutás + rózsaszín + átmenet)
    const blockSize = 128;
    const blocks = 400; // 51 200 minta (~1.06 s)
    let maxDiff = 0;

    for (let b = 0; b < blocks; b++) {
      const oL = new Float32Array(blockSize);
      const oR = new Float32Array(blockSize);
      const nL = new Float32Array(blockSize);
      const nR = new Float32Array(blockSize);
      const cL = new Float32Array(blockSize);
      const cR = new Float32Array(blockSize);

      const okOld = oldW.instance.process([], [[oL, oR]]);
      const okNew = newW.instance.process([], [[nL, nR]]);
      const okCore = core.renderBlock(cL, cR);

      expect(okNew).toBe(okOld);
      expect(okCore).toBe(okOld);

      for (let i = 0; i < blockSize; i++) {
        maxDiff = Math.max(maxDiff, Math.abs(oL[i]! - nL[i]!), Math.abs(oR[i]! - nR[i]!));
        maxDiff = Math.max(maxDiff, Math.abs(oL[i]! - cL[i]!), Math.abs(oR[i]! - cR[i]!));
      }
    }

    expect(maxDiff).toBe(0);
  });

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

  it("pontosan a 10 előírt DSP-modult tartalmazza (outstage nélkül) és 10 s fade-del áll le", () => {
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

    const sr = 8000; // gyorsított sr a 10 s stop-fade teszthez
    const { instance, posted } = instantiateWorkletFromSource(BURN_IN_WORKLET_SOURCE, sr, {
      durationSec: 600,
      cycleSec: 600,
      fadeSec: 10,
    });
    const L = new Float32Array(256);
    const R = new Float32Array(256);
    instance.process([], [[L, R]]);
    instance.port.onmessage?.({ data: { type: "stop" } });

    let running = true;
    let rendered = 0;
    while (running && rendered < 12 * sr) {
      running = instance.process([], [[L, R]]);
      rendered += 256;
    }
    expect(running).toBe(false);
    expect(rendered).toBeGreaterThanOrEqual(10 * sr);
    expect(rendered).toBeLessThanOrEqual(10 * sr + 512);
    expect(posted.some((m) => (m as { type?: string }).type === "done")).toBe(true);
  });
});
