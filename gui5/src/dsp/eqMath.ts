/**
 * EQ matematika: 12 szűrőtípus metaadatai, RBJ biquad helyi fallback (az RLC (BT) harang a motor képletével),
 * motor eq_response interpoláció (mag, fázis, csoportkésleltetés), autoPreamp,
 * és a spectrum (f0 warp) visszaképzése a log10 EQ frekvenciatengelyre.
 */
import { FS_MAX_HZ, FS_WARP_HZ, FS_WARP_SPAN } from "@/dsp/freqAxis";
import type { EqBandPayload, EqResponseMessage } from "@/ws/protocol";

export const EQ_FILTER_TYPES: ReadonlyArray<{ value: number; label: string }> = [
  { value: 0, label: "Off" },
  { value: 1, label: "Bell" },
  { value: 2, label: "Hi-pass" },
  { value: 3, label: "Hi-shelf" },
  { value: 4, label: "Lo-pass" },
  { value: 5, label: "Lo-shelf" },
  { value: 6, label: "Notch" },
  { value: 7, label: "Resonance" },
  { value: 8, label: "Allpass" },
  { value: 9, label: "Bandpass" },
  { value: 10, label: "Ladder-pass" },
  { value: 11, label: "Ladder-rej" },
];

export const EQ_FILTER_MODES: ReadonlyArray<{ value: number; label: string }> = [
  { value: 0, label: "RLC (BT)" },
  { value: 1, label: "RLC (MT)" },
  { value: 2, label: "BWC (BT)" },
  { value: 3, label: "BWC (MT)" },
  { value: 4, label: "LRX (BT)" },
  { value: 5, label: "LRX (MT)" },
  { value: 6, label: "APO (DR)" },
];

export const EQ_SLOPES: ReadonlyArray<{ value: number; label: string }> = [
  { value: 0, label: "x1" },
  { value: 1, label: "x2" },
  { value: 2, label: "x3" },
  { value: 3, label: "x4" },
];

export const EQ_GLOBAL_MODES: ReadonlyArray<{ value: number; label: string }> = [
  { value: 0, label: "IIR" },
  { value: 1, label: "FIR" },
  { value: 2, label: "FFT" },
  { value: 3, label: "SPM" },
];

export const EQ_DECRAMP_MODES: ReadonlyArray<{ value: number; label: string }> = [
  { value: 0, label: "Off" },
  { value: 1, label: "x2" },
  { value: 2, label: "x3" },
  { value: 3, label: "x4" },
];

export function bandHasGain(type: number): boolean {
  return type === 1 || type === 3 || type === 5 || type === 7 || type === 10 || type === 11;
}

export function bandHasWidth(type: number, mode: number): boolean {
  return type === 10 || type === 11 || (type === 9 && mode !== 6);
}

interface BiquadCoeffs {
  b0: number;
  b1: number;
  b2: number;
  a0: number;
  a1: number;
  a2: number;
  repeat: number;
}

/**
 * A motor RLC (BT) harangjának RBJ szerinti Q-ja, szakaszonként. A két szűrő ugyanaz a család, de a motornál
 * (lsp `Filter::calc_rlc_filter`, `include/room/engine_filter.hpp`) a szélesség az erősítéstől is függ:
 * H(p) = (1 + k·sin φ·p + p²) / (1 + k·cos φ·p + p²), φ = atan G, k = 2·(G + 1/G) / (1 + 2·Q). Az RBJ harang
 * p-tagjai √G/q és 1/(√G·q); a kettő egyenlőségéből q = (1 + 2·Q) / (2·√(G + 1/G)).
 * `n` szakasznál a motor G helyett G^(1/n)-nel, Q helyett Q/n-nel számol.
 */
export function engineBellQToRbj(qEngine: number, gainDb: number, n = 1): number {
  const g = Math.pow(10, gainDb / n / 20);
  return (1 + (2 * qEngine) / n) / (2 * Math.sqrt(g + 1 / g));
}

function buildBiquad(band: EqBandPayload, sr: number): BiquadCoeffs | null {
  if (band.type === 0) return null;
  const f = Math.min(sr * 0.49, Math.max(5, band.freq));
  const w0 = (2 * Math.PI * f) / sr;
  const cw = Math.cos(w0);
  const sw = Math.sin(w0);
  // APO (DR) módban a motor egyetlen szakaszt számol, a slope ott hatástalan (ee_dsp_lsp.cpp, calc_apo_filter)
  const repeat = band.mode === 6 ? 1 : Math.max(1, Math.min(4, (band.slope ?? 0) + 1));
  // Csak a bilineáris RLC harang számol így; a többi mód és a rezonancia képlete más, ott az RBJ közelítés marad
  const engineBell = band.type === 1 && band.mode === 0;
  const qIn = band.q || 1.0;
  const q = Math.max(0.05, engineBell ? engineBellQToRbj(qIn, band.gain, repeat) : qIn);
  const A = Math.pow(10, (engineBell ? band.gain / repeat : band.gain) / 40);
  const alpha = sw / (2 * q);
  const sA = 2 * Math.sqrt(A) * alpha;

  switch (band.type) {
    case 1: // Bell
    case 7: // Resonance
    case 10: // Ladder-pass (közelítés)
    case 11: // Ladder-rej (közelítés)
      return {
        b0: 1 + alpha * A,
        b1: -2 * cw,
        b2: 1 - alpha * A,
        a0: 1 + alpha / A,
        a1: -2 * cw,
        a2: 1 - alpha / A,
        repeat,
      };
    case 2: // Hi-pass
      return {
        b0: (1 + cw) / 2,
        b1: -(1 + cw),
        b2: (1 + cw) / 2,
        a0: 1 + alpha,
        a1: -2 * cw,
        a2: 1 - alpha,
        repeat,
      };
    case 3: // Hi-shelf
      return {
        b0: A * (A + 1 + (A - 1) * cw + sA),
        b1: -2 * A * (A - 1 + (A + 1) * cw),
        b2: A * (A + 1 + (A - 1) * cw - sA),
        a0: A + 1 - (A - 1) * cw + sA,
        a1: 2 * (A - 1 - (A + 1) * cw),
        a2: A + 1 - (A - 1) * cw - sA,
        repeat,
      };
    case 4: // Lo-pass
      return {
        b0: (1 - cw) / 2,
        b1: 1 - cw,
        b2: (1 - cw) / 2,
        a0: 1 + alpha,
        a1: -2 * cw,
        a2: 1 - alpha,
        repeat,
      };
    case 5: // Lo-shelf
      return {
        b0: A * (A + 1 - (A - 1) * cw + sA),
        b1: 2 * A * (A - 1 - (A + 1) * cw),
        b2: A * (A + 1 - (A - 1) * cw - sA),
        a0: A + 1 + (A - 1) * cw + sA,
        a1: -2 * (A - 1 + (A + 1) * cw),
        a2: A + 1 + (A - 1) * cw - sA,
        repeat,
      };
    case 6: // Notch
      return {
        b0: 1,
        b1: -2 * cw,
        b2: 1,
        a0: 1 + alpha,
        a1: -2 * cw,
        a2: 1 - alpha,
        repeat,
      };
    case 8: // Allpass
      return {
        b0: 1 - alpha,
        b1: -2 * cw,
        b2: 1 + alpha,
        a0: 1 + alpha,
        a1: -2 * cw,
        a2: 1 - alpha,
        repeat,
      };
    case 9: // Bandpass
      return {
        b0: alpha,
        b1: 0,
        b2: -alpha,
        a0: 1 + alpha,
        a1: -2 * cw,
        a2: 1 - alpha,
        repeat,
      };
    default:
      return null;
  }
}

/**
 * BWC módú (2, 3) felül- és aluláteresztő: a motorhoz hasonlóan 2 × (slope + 1)-ed rendű Butterworth-kaszkád
 * (LSP calc_bwc_filter; a q itt a jóság-eltérés, 0 = pontos Butterworth). Szakaszonként egy RBJ biquad a
 * megfelelő sarokfrekvenciával és Q-val.
 */
function buildBwcPass(band: EqBandPayload, sr: number): BiquadCoeffs[] {
  const order = 2 * (Math.max(0, Math.min(3, band.slope ?? 0)) + 1);
  const k = 1 / (1 + Math.max(0, band.q || 0));
  const out: BiquadCoeffs[] = [];
  for (let j = 0; j < order; j += 2) {
    const th = (((j + 1) * Math.PI) / 2) / order;
    const ts = Math.sin(th);
    const tc = Math.cos(th);
    const kf = ts * ts + k * k * tc * tc;
    const sec = buildBiquad(
      {
        ...band,
        mode: 6,
        slope: 0,
        gain: 0,
        freq: band.type === 2 ? band.freq / Math.sqrt(kf) : band.freq * Math.sqrt(kf),
        q: Math.sqrt(kf) / (2 * k * tc),
      },
      sr
    );
    if (sec) out.push(sec);
  }
  return out;
}

export function compileBands(bands: readonly EqBandPayload[], sr = 48000): BiquadCoeffs[] {
  const out: BiquadCoeffs[] = [];
  for (const b of bands) {
    if ((b.type === 2 || b.type === 4) && (b.mode === 2 || b.mode === 3)) {
      out.push(...buildBwcPass(b, sr));
      continue;
    }
    const c = buildBiquad(b, sr);
    if (c) out.push(c);
  }
  return out;
}

/** Helyi biquad magnitúdó (dB) és fázis (fok) egy frekvencián */
export function evalCompiledAt(
  compiled: readonly BiquadCoeffs[],
  freq: number,
  sr = 48000
): { magDb: number; phaseDeg: number } {
  const w = (2 * Math.PI * freq) / sr;
  const c1 = Math.cos(w);
  const s1 = Math.sin(w);
  const c2 = Math.cos(2 * w);
  const s2 = Math.sin(2 * w);
  let magDb = 0;
  let phaseRad = 0;

  for (let i = 0; i < compiled.length; i++) {
    const c = compiled[i]!;
    const nr = c.b0 + c.b1 * c1 + c.b2 * c2;
    const ni = -(c.b1 * s1 + c.b2 * s2);
    const dr = c.a0 + c.a1 * c1 + c.a2 * c2;
    const di = -(c.a1 * s1 + c.a2 * s2);
    const num2 = nr * nr + ni * ni;
    const den2 = dr * dr + di * di;
    if (den2 > 1e-24 && num2 > 1e-24) {
      magDb += c.repeat * 10 * Math.log10(num2 / den2);
    }
    const ph = Math.atan2(ni, nr) - Math.atan2(di, dr);
    phaseRad += c.repeat * ph;
  }

  let deg = (phaseRad * 180) / Math.PI;
  deg = ((((deg + 180) % 360) + 360) % 360) - 180;
  return { magDb, phaseDeg: deg };
}

export function unwrapDeltaDeg(dp: number): number {
  let d = dp;
  while (d > 180) d -= 360;
  while (d < -180) d += 360;
  return d;
}

export function evalLocalGroupDelayMs(
  compiled: readonly BiquadCoeffs[],
  freq: number,
  sr = 48000
): number {
  const df = Math.max(0.5, freq * 0.002);
  const p1 = evalCompiledAt(compiled, Math.max(5, freq - df), sr).phaseDeg;
  const p2 = evalCompiledAt(compiled, Math.min(sr * 0.49, freq + df), sr).phaseDeg;
  const dp = unwrapDeltaDeg(p2 - p1);
  return (-(dp / 360) / (2 * df)) * 1000;
}

/** Motor eq_response interpoláció log-frekvencia mentén */
export function evalEngineResponseAt(
  resp: EqResponseMessage,
  freq: number,
  channel: "L" | "R" = "L"
): { magDb: number; phaseDeg: number; delayMs: number } | null {
  const freqs = resp.freq;
  const mags = channel === "R" && Array.isArray(resp.magR) ? resp.magR : resp.mag;
  const phases = channel === "R" && Array.isArray(resp.phaseR) ? resp.phaseR : resp.phase;
  if (!freqs || !mags || freqs.length < 2 || mags.length !== freqs.length) return null;

  const n = freqs.length;
  const fClamped = Math.min(freqs[n - 1]!, Math.max(freqs[0]!, freq));
  let lo = 0;
  let hi = n - 1;
  while (hi - lo > 1) {
    const mid = (lo + hi) >> 1;
    if (freqs[mid]! <= fClamped) lo = mid;
    else hi = mid;
  }

  const f0 = freqs[lo]!;
  const f1 = freqs[hi]!;
  const lf0 = Math.log(Math.max(1e-3, f0));
  const lf1 = Math.log(Math.max(1e-3, f1));
  const t = lf1 > lf0 ? (Math.log(Math.max(1e-3, fClamped)) - lf0) / (lf1 - lf0) : 0;

  const magDb = mags[lo]! + (mags[hi]! - mags[lo]!) * t;
  const latMs = ((resp.latency ?? 0) / (resp.sr ?? 48000)) * 1000;

  if ((resp.mode ?? 0) !== 0 || !phases || phases.length !== n) {
    return { magDb, phaseDeg: 0, delayMs: latMs };
  }

  const p0 = phases[lo]!;
  const p1 = p0 + unwrapDeltaDeg(phases[hi]! - p0);
  let phaseDeg = p0 + (p1 - p0) * t;
  phaseDeg = ((((phaseDeg + 180) % 360) + 360) % 360) - 180;

  // A késés a fázis meredeksége. Két rácspont között ez állandó volna, és a vonal lépcsősnek látszana (P8); ezért a
  // rácspontokban a két szomszédos szakasz átlaga áll, közöttük pedig egyenletesen megy át egyikből a másikba.
  const segment = (k: number) =>
    (-(unwrapDeltaDeg(phases[k + 1]! - phases[k]!) / 360) / Math.max(1e-3, freqs[k + 1]! - freqs[k]!)) * 1000;
  const node = (k: number) => (segment(Math.max(0, k - 1)) + segment(Math.min(n - 2, k))) / 2;
  const delayMs = node(lo) + (node(hi) - node(lo)) * t + latMs;
  return { magDb, phaseDeg, delayMs };
}

/**
 * Az EQ-grafikon egy pontja (görbe, fázis, csoportkésleltetés), azt mutatva, ami ténylegesen szól.
 *
 * A motor eq_response-a az élő úton futó beállításból készül, és a mode mezője is a futó módot adja: ha a késési korlát
 * (Linux, macOS rendszerhang-útja) az EQ-t IIR-re lépteti, a válasz IIR-fázist és 0 késést ad, akkor is, ha a választó
 * FIR / FFT / SPM. Ezért a válasz a mérvadó, nem a választott mód. Válasz nélkül helyi számítás `fallbackMode`-dal
 * (a futó mód; nem IIR-ben a fázis 0, a késés helyben nem ismert).
 */
export function evalDisplayPoint(
  resp: EqResponseMessage | null,
  compiled: readonly BiquadCoeffs[],
  freq: number,
  sr: number,
  channel: "L" | "R",
  fallbackMode: number
): { magDb: number; phaseDeg: number; delayMs: number } {
  if (compiled.length === 0) return { magDb: 0, phaseDeg: 0, delayMs: 0 };
  if (resp) {
    const eng = evalEngineResponseAt(resp, freq, channel);
    if (eng && Number.isFinite(eng.magDb) && eng.magDb > -90) return eng;
  }
  const loc = evalCompiledAt(compiled, freq, sr);
  return {
    magDb: loc.magDb,
    phaseDeg: fallbackMode === 0 ? loc.phaseDeg : 0,
    delayMs: fallbackMode === 0 ? evalLocalGroupDelayMs(compiled, freq, sr) : 0,
  };
}

/**
 * „Végig lineáris” mély sávok (FIR / FFT mód): a kernel a keskeny, mély sávokat simítja, ezért ott nem a sávok névleges
 * görbéje szól.
 */
export interface LinearKernel {
  mode: 1 | 2; // FIR, FFT
  /** FIR: a decramp tényleges szorzója (a kernel ezen a rátán készül); FFT módban nincs hatása */
  oversampling: number;
  /** A névleges görbe is megszólalhat (IIR-re léptetett élő út, vagy a lejátszó saját, hosszabb szűrője) */
  alsoExact: boolean;
}

/** Ennyi rácspont fölött a kernel simítása elhanyagolható: ott a névleges görbe számít. */
const KERNEL_STEPS = 128;

/** A Blackman–Nuttall-ablak transzformáltja (`src/ee_dsp_lsp.cpp`, `blackmanNuttallWeight`) */
function blackmanNuttallWeight(x: number): number {
  const sinc = (v: number) => (Math.abs(v) < 1e-9 ? 1 : Math.sin(Math.PI * v) / (Math.PI * v));
  let w = 0.3635819 * sinc(x);
  [0.4891775, 0.1365995, 0.0106411].forEach((a, i) => {
    w += 0.5 * a * (sinc(x - i - 1) + sinc(x + i + 1));
  });
  return w;
}

const FIR_INNER = Array.from({ length: 21 }, (_, j) => blackmanNuttallWeight(0.5 * (j - 10)));

/**
 * A kernel tényleges erősítése dB-ben: ugyanaz a képlet, mint a motorban (`AqEq::kernelGain`), automatikus
 * kernelhosszal (`Equalizer::firRankFor`).
 */
export function linearKernelGainDb(
  compiled: readonly BiquadCoeffs[],
  sr: number,
  kernel: Pick<LinearKernel, "mode" | "oversampling">
): (freq: number) => number {
  const rank = sr < 88200 ? 12 : sr < 176400 ? 13 : sr < 352800 ? 14 : 15;
  const fir = kernel.mode === 1;
  const step = (sr * (fir ? kernel.oversampling : 1)) / 2 ** rank;
  const quarter = new Map<number, { re: number; im: number }>(); // negyedlépésenként
  const at = (q: number) => {
    let v = quarter.get(Math.abs(q));
    if (!v) {
      const e = evalCompiledAt(compiled, Math.max(0.5, Math.abs(q) * 0.25 * step), sr);
      const m = 10 ** (e.magDb / 20);
      const p = (e.phaseDeg * Math.PI) / 180;
      v = { re: m * Math.cos(p), im: m * Math.sin(p) };
      quarter.set(Math.abs(q), v);
    }
    return q < 0 ? { re: v.re, im: -v.im } : v;
  };
  const points = new Map<number, number>();
  const point = (k: number) => {
    let g = points.get(k);
    if (g === undefined) {
      if (fir) {
        let re = 0;
        let im = 0;
        let sum = 0;
        FIR_INNER.forEach((w, j) => {
          const h = at(4 * k + j - 10);
          re += w * h.re;
          im += w * h.im;
          sum += w;
        });
        g = Math.hypot(re, im) / sum;
      } else {
        const h = at(4 * k);
        g = Math.hypot(h.re, h.im);
      }
      points.set(k, g);
    }
    return g;
  };
  return (freq) => {
    const x = freq / step;
    if (x > KERNEL_STEPS) return evalCompiledAt(compiled, freq, sr).magDb;
    const first = Math.floor(x) - 4;
    let sum = 0;
    let weights = 0;
    for (let k = first; k < first + 10; k++) {
      const w = blackmanNuttallWeight(x - k);
      sum += w * point(k);
      weights += w;
    }
    return 20 * Math.log10(Math.max(Math.abs(sum / weights), 1e-6));
  };
}

/**
 * 600 log-ponton számított csúcsból klippelés elleni ajánlott preamp (-36..0 dB, 0.5 dB lépés). `kernel`: „Végig
 * lineáris” mély sávoknál a simított görbe csúcsa számít (és a névlegesé is, ha az is megszólalhat).
 */
export function computeAutoPreamp(
  bands: readonly EqBandPayload[],
  bandsR: readonly EqBandPayload[],
  eqSplit: boolean,
  sr = 48000,
  kernel: LinearKernel | null = null
): { peakDb: number; recommendedPreamp: number } {
  const curve = (list: readonly EqBandPayload[]) => {
    const c = compileBands(list, sr);
    const exact = (f: number) => evalCompiledAt(c, f, sr).magDb;
    if (!kernel) return exact;
    const smooth = linearKernelGainDb(c, sr, kernel);
    return kernel.alsoExact ? (f: number) => Math.max(exact(f), smooth(f)) : smooth;
  };
  const cL = curve(bands);
  const cR = eqSplit ? curve(bandsR) : null;
  const lo = Math.log10(20);
  const hi = Math.log10(20000);
  let peak = 0;

  for (let i = 0; i <= 600; i++) {
    const f = Math.pow(10, lo + ((hi - lo) * i) / 600);
    const m = Math.max(cL(f), cR ? cR(f) : 0);
    if (m > peak) peak = m;
  }

  const recommendedPreamp =
    peak <= 0 ? 0.0 : Math.max(-36, -Math.ceil((peak + 0.3) * 2) / 2);
  return {
    peakDb: Number(peak.toFixed(1)),
    recommendedPreamp: Number(recommendedPreamp.toFixed(1)),
  };
}

export type PreampOrigin = "clean" | "manual" | "auto" | "profile";

/** Ennyivel mehet a nettó görbe (EQ + preamp) 0 dB fölé, mielőtt a védelem közbelép (a 4.x felület küszöbe). */
export const PREAMP_CLIP_MARGIN_DB = 0.1;

/**
 * Túlvezérlés elleni védelem a 4.x felület szabálya szerint (`gui_integrated_system.html`, `drawEq`):
 * - kézi, profilból vagy fájlból jött preamp marad, amíg a nettó görbecsúcs (EQ + preamp) legfeljebb +0,1 dB;
 * - ha e fölé menne, a preamp automatikus módba vált, és a `computeAutoPreamp` értékére áll;
 * - automatikus módban a preamp követi a görbét le és fel is, legfeljebb 0 dB-ig (0 dB-nél „tiszta” lesz).
 * `changed`: a preamp vagy az eredete változott.
 */
export function computePreampGuard(
  bands: readonly EqBandPayload[],
  bandsR: readonly EqBandPayload[],
  eqSplit: boolean,
  preamp: number,
  origin: PreampOrigin,
  sr = 48000,
  kernel: LinearKernel | null = null
): { preamp: number; origin: PreampOrigin; changed: boolean; peakDb: number } {
  const { peakDb, recommendedPreamp } = computeAutoPreamp(bands, bandsR, eqSplit, sr, kernel);
  const auto = origin === "auto" || peakDb + preamp > PREAMP_CLIP_MARGIN_DB;
  if (!auto) return { preamp, origin, changed: false, peakDb };
  const nextOrigin: PreampOrigin = recommendedPreamp < 0 ? "auto" : "clean";
  const changed = Math.abs(recommendedPreamp - preamp) > 0.005 || nextOrigin !== origin;
  return { preamp: recommendedPreamp, origin: nextOrigin, changed, peakDb };
}

/**
 * A motor `spectrum` üzenetének (f0 warp tengely, 160 bin, 0..1 = -90..0 dBFS)
 * kiolvasása egy adott f (Hz) frekvencián – így az élő spektrum pontosan az EQ tengelyére illeszkedik.
 */
export function sampleSpectrumAtFreq(
  f: number,
  levels: readonly number[],
  f0?: number
): number {
  const n = levels.length;
  if (n === 0 || f <= 0) return 0;

  let pos: number;
  if (typeof f0 === "number" && f0 > 0) {
    const span = f0 === FS_WARP_HZ ? FS_WARP_SPAN : Math.log1p(FS_MAX_HZ / f0);
    const u = Math.log1p(Math.min(FS_MAX_HZ, Math.max(0, f)) / f0) / span;
    pos = u * n - 0.5;
  } else {
    if (f < 10) return 0;
    const u = (Math.log10(Math.min(FS_MAX_HZ, f)) - 1) / (Math.log10(FS_MAX_HZ) - 1);
    pos = u * n - 0.5;
  }

  const i0 = Math.max(0, Math.min(n - 1, Math.floor(pos)));
  const i1 = Math.max(0, Math.min(n - 1, i0 + 1));
  const frac = Math.max(0, Math.min(1, pos - i0));
  return (levels[i0] ?? 0) * (1 - frac) + (levels[i1] ?? 0) * frac;
}
