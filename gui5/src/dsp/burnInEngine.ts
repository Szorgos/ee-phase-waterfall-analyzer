/**
 * Burn-in (fejhallgató-bejárató) AudioWorklet zajgenerátor és bitpontos TS referencia.
 * Forrás: gui_integrated_system.html L13301–L13430 (rózsaszín/barna/fehér ciklus,
 * 20 Hz LR4 HPF, -30 dBFS RMS, -18 dBFS soft-limit, 10 s fade).
 */
import type { DspModuleId } from "@/ws/protocol";

export const BURN_IN_MINUTES = [10, 60, 240, 480, 720, 960, 1440, 2160, 2880] as const;

/** A burn-in alatt kikapcsolt és utána visszaállított 10 DSP-modul (outstage szándékosan nincs benne). */
export const BURN_IN_MODULES: readonly DspModuleId[] = [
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
];

export const BURN_IN_SAVED_KEY = "aqulify_burnin_saved";

export interface BiquadCoefficients {
  b0: number;
  b1: number;
  b2: number;
  a1: number;
  a2: number;
}

export class BurnInRng {
  private s: number;
  constructor(seed: number) {
    this.s = (seed >>> 0) || 1;
  }
  next(): number {
    let x = this.s;
    x ^= x << 13;
    x ^= x >>> 17;
    x ^= x << 5;
    this.s = x >>> 0;
    return this.s / 2147483648 - 1;
  }
}

export class BurnInNoise {
  private kind: "pink" | "brown" | "white";
  private rng: BurnInRng;
  private b: Float64Array;
  private brown: number;

  constructor(kind: "pink" | "brown" | "white", seed: number) {
    this.kind = kind;
    this.rng = new BurnInRng(seed);
    this.b = new Float64Array(7);
    this.brown = 0;
  }

  next(): number {
    const w = this.rng.next();
    if (this.kind === "white") return w;
    if (this.kind === "brown") {
      this.brown = (this.brown + 0.02 * w) / 1.02;
      return this.brown * 3.5;
    }
    const b = this.b;
    b[0] = 0.99886 * b[0]! + w * 0.0555179;
    b[1] = 0.99332 * b[1]! + w * 0.0750759;
    b[2] = 0.96900 * b[2]! + w * 0.1538520;
    b[3] = 0.86650 * b[3]! + w * 0.3104856;
    b[4] = 0.55000 * b[4]! + w * 0.5329522;
    b[5] = -0.7616 * b[5]! - w * 0.0168980;
    const out = b[0]! + b[1]! + b[2]! + b[3]! + b[4]! + b[5]! + b[6]! + w * 0.5362;
    b[6] = w * 0.115926;
    return out * 0.11;
  }
}

export function hpCoeffs(fc: number, sr: number, q: number): BiquadCoefficients {
  const w0 = (2 * Math.PI * fc) / sr;
  const cw = Math.cos(w0);
  const al = Math.sin(w0) / (2 * q);
  const a0 = 1 + al;
  return {
    b0: (1 + cw) / 2 / a0,
    b1: -(1 + cw) / a0,
    b2: (1 + cw) / 2 / a0,
    a1: (-2 * cw) / a0,
    a2: (1 - al) / a0,
  };
}

export class BurnInBiquad {
  private c: BiquadCoefficients;
  private z1 = 0;
  private z2 = 0;

  constructor(c: BiquadCoefficients) {
    this.c = c;
  }

  process(x: number): number {
    const c = this.c;
    const y = c.b0 * x + this.z1;
    this.z1 = c.b1 * x - c.a1 * y + this.z2;
    this.z2 = c.b2 * x - c.a2 * y;
    return y;
  }
}

export function softLimit(v: number, peak: number): number {
  const k = 0.7 * peak;
  const a = Math.abs(v);
  if (a <= k) return v;
  return Math.sign(v) * (k + (peak - k) * Math.tanh((a - k) / (peak - k)));
}

export function calibrateBurnInGain(
  kind: "pink" | "brown" | "white",
  sr: number,
  targetRms: number,
  hc: BiquadCoefficients
): number {
  const n = new BurnInNoise(kind, 12345);
  const h1 = new BurnInBiquad(hc);
  const h2 = new BurnInBiquad(hc);
  let s = 0;
  for (let i = 0; i < sr; i++) {
    const v = h2.process(h1.process(n.next()));
    s += v * v;
  }
  const rms = Math.sqrt(s / sr);
  return rms > 0 ? targetRms / rms : 1;
}

/**
 * Determinisztikus minta-generátor egységteszthez (bitre azonos az AudioWorklet processzorral).
 */
export class BurnInProcessorCore {
  private sr: number;
  private total: number;
  private cycle: number;
  private seg: number;
  private ramp: number;
  private fadeLen: number;
  private peak: number;
  private gain: [number, number, number];
  private chains: Array<Array<{ noise: BurnInNoise; h1: BurnInBiquad; h2: BurnInBiquad }>>;
  public pos = 0;
  public stopAt = -1;
  public finished = false;

  constructor(opts: { sampleRate: number; durationSec?: number; cycleSec?: number; fadeSec?: number }) {
    this.sr = opts.sampleRate;
    this.total = Math.round((opts.durationSec ?? 600) * this.sr);
    this.cycle = Math.round((opts.cycleSec ?? 600) * this.sr);
    this.seg = Math.round(this.cycle * 0.3);
    this.ramp = Math.max(1, Math.min(Math.round(5 * this.sr), Math.floor(this.seg / 2)));
    this.fadeLen = Math.max(1, Math.round((opts.fadeSec ?? 10) * this.sr));
    this.peak = Math.pow(10, -18 / 20);
    const target = Math.pow(10, -30 / 20);
    const hc = hpCoeffs(20, this.sr, Math.SQRT1_2);
    const types = ["pink", "brown", "white"] as const;
    this.gain = [
      calibrateBurnInGain("pink", this.sr, target, hc),
      calibrateBurnInGain("brown", this.sr, target, hc),
      calibrateBurnInGain("white", this.sr, target, hc),
    ];
    this.chains = [0, 1].map((c) =>
      types.map((t, k) => ({
        noise: new BurnInNoise(t, 1000 * (c + 1) + 7 * (k + 1)),
        h1: new BurnInBiquad(hc),
        h2: new BurnInBiquad(hc),
      }))
    );
  }

  requestStop(): void {
    if (this.stopAt < 0) this.stopAt = this.pos + this.fadeLen;
  }

  renderBlock(left: Float32Array, right: Float32Array): boolean {
    if (this.finished) return false;
    const frames = left.length;
    const out = [left, right];
    for (let i = 0; i < frames; i++) {
      const done = this.pos >= this.total || (this.stopAt >= 0 && this.pos >= this.stopAt);
      if (done) {
        for (let c = 0; c < out.length; c++) out[c]![i] = 0;
        this.finished = true;
        return false;
      }
      const t = this.pos % this.cycle;
      let master = 1;
      if (this.pos < this.fadeLen) master = this.pos / this.fadeLen;
      const remain = this.total - this.pos;
      if (remain < this.fadeLen) master = Math.min(master, remain / this.fadeLen);
      if (this.stopAt >= 0) master = Math.min(master, Math.max(0, (this.stopAt - this.pos) / this.fadeLen));
      const env = [0, 0, 0];
      for (let k = 0; k < 3; k++) {
        const s0 = k * this.seg;
        const s1 = s0 + this.seg;
        if (t >= s0 && t < s1) env[k] = Math.min(1, (t - s0) / this.ramp, (s1 - t) / this.ramp);
      }
      for (let c = 0; c < out.length; c++) {
        const ch = this.chains[c < 2 ? c : 0]!;
        let v = 0;
        for (let k = 0; k < 3; k++) {
          const x = ch[k]!;
          const y = x.h2.process(x.h1.process(x.noise.next()));
          v += env[k]! * this.gain[k]! * y;
        }
        v *= master;
        out[c]![i] = softLimit(v, this.peak);
      }
      this.pos++;
    }
    return true;
  }
}

/**
 * Beágyazott AudioWorklet processzor forráskódja (`data:application/javascript` betöltéshez, file:// kompatibilis).
 * Együtthatói, seedjei és feldolgozási sorrendje bitre egyeznek a 4.0 `BURN_IN_WORKLET` kódjával (gui_integrated_system.html L13302–L13425).
 */
export const BURN_IN_WORKLET_SOURCE = `
class BurnInProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    const o = (options && options.processorOptions) || {};
    const sr = sampleRate;
    this.sr = sr;
    this.cycle = Math.round((o.cycleSec || 600) * sr);
    this.seg = Math.round(this.cycle * 0.3);
    this.ramp = Math.max(1, Math.min(Math.round(5 * sr), Math.floor(this.seg / 2)));
    this.fadeLen = Math.max(1, Math.round((o.fadeSec || 10) * sr));
    this.total = Math.round((o.durationSec || 600) * sr);
    this.pos = 0;
    this.stopAt = -1;
    this.finished = false;
    this.peak = Math.pow(10, -18 / 20);
    const target = Math.pow(10, -30 / 20);
    const hc = hpCoeffs(20, sr, Math.SQRT1_2);
    const types = ['pink', 'brown', 'white'];
    this.gain = types.map((t) => target / calibrate(t, hc, sr));
    this.chains = [0, 1].map((c) => types.map((t, k) => ({
      noise: new Noise(t, 1000 * (c + 1) + 7 * (k + 1)),
      h1: new Biquad(hc), h2: new Biquad(hc)
    })));
    this.port.onmessage = (e) => {
      if (e.data && e.data.type === 'stop' && this.stopAt < 0) this.stopAt = this.pos + this.fadeLen;
    };
  }
  process(inputs, outputs) {
    if (this.finished) return false;
    const out = outputs[0];
    if (!out || out.length === 0) return true;
    const frames = out[0].length;
    for (let i = 0; i < frames; i++) {
      const done = this.pos >= this.total || (this.stopAt >= 0 && this.pos >= this.stopAt);
      if (done) {
        for (let c = 0; c < out.length; c++) out[c][i] = 0;
        this.finished = true;
        this.port.postMessage({ type: 'done' });
        return false;
      }
      const t = this.pos % this.cycle;
      let master = 1;
      if (this.pos < this.fadeLen) master = this.pos / this.fadeLen;
      const remain = this.total - this.pos;
      if (remain < this.fadeLen) master = Math.min(master, remain / this.fadeLen);
      if (this.stopAt >= 0) master = Math.min(master, Math.max(0, (this.stopAt - this.pos) / this.fadeLen));
      const env = [0, 0, 0];
      for (let k = 0; k < 3; k++) {
        const s0 = k * this.seg, s1 = s0 + this.seg;
        if (t >= s0 && t < s1) env[k] = Math.min(1, (t - s0) / this.ramp, (s1 - t) / this.ramp);
      }
      for (let c = 0; c < out.length; c++) {
        const ch = this.chains[c < 2 ? c : 0];
        let v = 0;
        for (let k = 0; k < 3; k++) {
          const x = ch[k];
          const y = x.h2.process(x.h1.process(x.noise.next()));
          v += env[k] * this.gain[k] * y;
        }
        v *= master;
        out[c][i] = softLimit(v, this.peak);
      }
      this.pos++;
      if (this.pos % this.sr === 0) this.port.postMessage({ type: 'progress', pos: this.pos });
    }
    return true;
  }
}
class Rng {
  constructor(seed) { this.s = (seed >>> 0) || 1; }
  next() {
    let x = this.s;
    x ^= x << 13; x ^= x >>> 17; x ^= x << 5;
    this.s = x >>> 0;
    return this.s / 2147483648 - 1;
  }
}
class Noise {
  constructor(type, seed) { this.type = type; this.rng = new Rng(seed); this.b = [0, 0, 0, 0, 0, 0, 0]; this.brown = 0; }
  next() {
    const w = this.rng.next();
    if (this.type === 'white') return w;
    if (this.type === 'brown') { this.brown = (this.brown + 0.02 * w) / 1.02; return this.brown * 3.5; }
    const b = this.b;
    b[0] = 0.99886 * b[0] + w * 0.0555179;
    b[1] = 0.99332 * b[1] + w * 0.0750759;
    b[2] = 0.96900 * b[2] + w * 0.1538520;
    b[3] = 0.86650 * b[3] + w * 0.3104856;
    b[4] = 0.55000 * b[4] + w * 0.5329522;
    b[5] = -0.7616 * b[5] - w * 0.0168980;
    const out = b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + w * 0.5362;
    b[6] = w * 0.115926;
    return out * 0.11;
  }
}
class Biquad {
  constructor(c) { this.c = c; this.z1 = 0; this.z2 = 0; }
  process(x) {
    const c = this.c;
    const y = c.b0 * x + this.z1;
    this.z1 = c.b1 * x - c.a1 * y + this.z2;
    this.z2 = c.b2 * x - c.a2 * y;
    return y;
  }
}
function softLimit(v, peak) {
  const k = 0.7 * peak, a = Math.abs(v);
  if (a <= k) return v;
  return Math.sign(v) * (k + (peak - k) * Math.tanh((a - k) / (peak - k)));
}
function hpCoeffs(fc, sr, q) {
  const w0 = 2 * Math.PI * fc / sr, cw = Math.cos(w0), al = Math.sin(w0) / (2 * q), a0 = 1 + al;
  return { b0: (1 + cw) / 2 / a0, b1: -(1 + cw) / a0, b2: (1 + cw) / 2 / a0, a1: -2 * cw / a0, a2: (1 - al) / a0 };
}
function calibrate(type, hc, sr) {
  const n = new Noise(type, 12345), h1 = new Biquad(hc), h2 = new Biquad(hc);
  let s = 0;
  for (let i = 0; i < sr; i++) { const y = h2.process(h1.process(n.next())); s += y * y; }
  return Math.sqrt(s / sr);
}
registerProcessor('aqulify-burnin', BurnInProcessor);
`;
