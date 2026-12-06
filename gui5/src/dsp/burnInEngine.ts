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
  private ch: Array<Array<{ n: BurnInNoise; h1: BurnInBiquad; h2: BurnInBiquad }>>;
  public pos = 0;
  public stopAt = -1;

  constructor(opts: { sampleRate: number; durationSec?: number; cycleSec?: number; fadeSec?: number }) {
    this.sr = opts.sampleRate;
    this.total = Math.round((opts.durationSec ?? 600) * this.sr);
    this.cycle = Math.round((opts.cycleSec ?? 600) * this.sr);
    this.seg = Math.round(this.cycle * 0.3);
    this.ramp = Math.max(1, Math.min(Math.round(5 * this.sr), Math.floor(this.seg / 2)));
    this.fadeLen = Math.max(1, Math.round((opts.fadeSec ?? 10) * this.sr));
    this.peak = Math.pow(10, -18 / 20);
    const targetRms = Math.pow(10, -30 / 20);
    const hc = hpCoeffs(20, this.sr, Math.SQRT1_2);
    const kinds = ["pink", "brown", "white"] as const;
    this.gain = [
      calibrateBurnInGain("pink", this.sr, targetRms, hc),
      calibrateBurnInGain("brown", this.sr, targetRms, hc),
      calibrateBurnInGain("white", this.sr, targetRms, hc),
    ];
    this.ch = [0, 1].map((c) =>
      kinds.map((k, i) => ({
        n: new BurnInNoise(k, 1000 * (c + 1) + 7 * (i + 1)),
        h1: new BurnInBiquad(hc),
        h2: new BurnInBiquad(hc),
      }))
    );
  }

  requestStop(): void {
    if (this.stopAt < 0) this.stopAt = this.pos + this.fadeLen;
  }

  renderBlock(left: Float32Array, right: Float32Array): boolean {
    const n = left.length;
    for (let i = 0; i < n; i++) {
      if (this.pos >= this.total || (this.stopAt >= 0 && this.pos >= this.stopAt)) {
        for (let j = i; j < n; j++) {
          left[j] = 0;
          right[j] = 0;
        }
        return false;
      }
      let env = 1;
      if (this.pos < this.fadeLen) env = Math.min(env, this.pos / this.fadeLen);
      const rem = this.total - this.pos;
      if (rem < this.fadeLen) env = Math.min(env, rem / this.fadeLen);
      if (this.stopAt >= 0) {
        const srem = this.stopAt - this.pos;
        env = Math.min(env, Math.max(0, srem / this.fadeLen));
      }
      const cpos = this.pos % this.cycle;
      const idx = Math.floor(cpos / this.seg);
      let sEnv = 0;
      if (idx < 3) {
        const off = cpos - idx * this.seg;
        sEnv = 1;
        if (off < this.ramp) sEnv = Math.min(sEnv, off / this.ramp);
        if (this.seg - off < this.ramp) sEnv = Math.min(sEnv, (this.seg - off) / this.ramp);
      }
      const m = env * sEnv;
      for (let c = 0; c < 2; c++) {
        let v = 0;
        if (idx < 3 && m > 0) {
          const st = this.ch[c]![idx]!;
          v = st.h2.process(st.h1.process(st.n.next())) * this.gain[idx]! * m;
          v = softLimit(v, this.peak);
        }
        if (c === 0) left[i] = v;
        else right[i] = v;
      }
      this.pos++;
    }
    return true;
  }
}

/**
 * Beágyazott AudioWorklet processzor forráskódja (`data:application/javascript` betöltéshez, file:// kompatibilis).
 * Együtthatói, seedjei és feldolgozási sorrendje bitre egyeznek a 4.0 `BURN_IN_WORKLET` kódjával.
 */
export const BURN_IN_WORKLET_SOURCE = `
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
  constructor(kind, seed) { this.kind = kind; this.rng = new Rng(seed); this.b = new Float64Array(7); this.brown = 0; }
  next() {
    const w = this.rng.next();
    if (this.kind === 'white') return w;
    if (this.kind === 'brown') { this.brown = (this.brown + 0.02 * w) / 1.02; return this.brown * 3.5; }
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
function hpCoeffs(fc, sr, q) {
  const w0 = 2 * Math.PI * fc / sr, cw = Math.cos(w0), al = Math.sin(w0) / (2 * q), a0 = 1 + al;
  return { b0: (1 + cw) / 2 / a0, b1: -(1 + cw) / a0, b2: (1 + cw) / 2 / a0, a1: -2 * cw / a0, a2: (1 - al) / a0 };
}
class Biquad {
  constructor(c) { this.c = c; this.z1 = 0; this.z2 = 0; }
  process(x) {
    const c = this.c, y = c.b0 * x + this.z1;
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
function calibrate(kind, sr, targetRms, hc) {
  const n = new Noise(kind, 12345), h1 = new Biquad(hc), h2 = new Biquad(hc);
  let s = 0;
  for (let i = 0; i < sr; i++) { const v = h2.process(h1.process(n.next())); s += v * v; }
  const rms = Math.sqrt(s / sr);
  return rms > 0 ? targetRms / rms : 1;
}
class BurnInProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    const o = (options && options.processorOptions) || {};
    this.sr = sampleRate;
    this.total = Math.round((o.durationSec || 600) * this.sr);
    this.cycle = Math.round((o.cycleSec || 600) * this.sr);
    this.seg = Math.round(this.cycle * 0.3);
    this.ramp = Math.max(1, Math.min(Math.round(5 * this.sr), Math.floor(this.seg / 2)));
    this.fadeLen = Math.max(1, Math.round((o.fadeSec || 10) * this.sr));
    this.peak = Math.pow(10, -18 / 20);
    const targetRms = Math.pow(10, -30 / 20);
    const hc = hpCoeffs(20, this.sr, Math.SQRT1_2);
    const kinds = ['pink', 'brown', 'white'];
    this.gain = kinds.map(k => calibrate(k, this.sr, targetRms, hc));
    this.ch = [0, 1].map(c => kinds.map((k, i) => ({
      n: new Noise(k, 1000 * (c + 1) + 7 * (i + 1)),
      h1: new Biquad(hc), h2: new Biquad(hc)
    })));
    this.pos = 0;
    this.stopAt = -1;
    this.port.onmessage = (e) => {
      if (e.data && e.data.type === 'stop' && this.stopAt < 0) {
        this.stopAt = this.pos + this.fadeLen;
      }
    };
  }
  process(inputs, outputs) {
    const out = outputs[0];
    if (!out || out.length === 0) return true;
    const L = out[0], R = out[1] || out[0], n = L.length;
    for (let i = 0; i < n; i++) {
      if (this.pos >= this.total || (this.stopAt >= 0 && this.pos >= this.stopAt)) {
        for (let j = i; j < n; j++) { L[j] = 0; if (out[1]) R[j] = 0; }
        this.port.postMessage({ type: 'done' });
        return false;
      }
      let env = 1;
      if (this.pos < this.fadeLen) env = Math.min(env, this.pos / this.fadeLen);
      const rem = this.total - this.pos;
      if (rem < this.fadeLen) env = Math.min(env, rem / this.fadeLen);
      if (this.stopAt >= 0) env = Math.min(env, Math.max(0, (this.stopAt - this.pos) / this.fadeLen));
      const cpos = this.pos % this.cycle;
      const idx = Math.floor(cpos / this.seg);
      let sEnv = 0;
      if (idx < 3) {
        const off = cpos - idx * this.seg;
        sEnv = 1;
        if (off < this.ramp) sEnv = Math.min(sEnv, off / this.ramp);
        if (this.seg - off < this.ramp) sEnv = Math.min(sEnv, (this.seg - off) / this.ramp);
      }
      const m = env * sEnv;
      for (let c = 0; c < 2; c++) {
        let v = 0;
        if (idx < 3 && m > 0) {
          const st = this.ch[c][idx];
          v = st.h2.process(st.h1.process(st.n.next())) * this.gain[idx] * m;
          v = softLimit(v, this.peak);
        }
        if (c === 0) L[i] = v; else if (out[1]) R[i] = v;
      }
      this.pos++;
      if (this.pos % this.sr === 0) this.port.postMessage({ type: 'progress', pos: this.pos });
    }
    return true;
  }
}
registerProcessor('aqulify-burnin', BurnInProcessor);
`;
