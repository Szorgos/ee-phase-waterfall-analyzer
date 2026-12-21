/*
 * BEFAGYASZTOTT REFERENCIA – a régi (4.x) felület (gui_integrated_system.html) szó szerinti részletei a 3dc4864
 * commitból. A 4.x felület megszűnt (2026-12-21); a gui5 paritástesztjei (burnin-parity, room-math-parity) ezt a
 * fájlt futtatják vm-ben, hogy a régi viselkedéssel való egyezés bizonyítéka megmaradjon. Kézzel ne szerkeszd,
 * és a felület nem tölti be.
 */

const BURN_IN_WORKLET = `
class BurnInProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    const o = options.processorOptions;
    const sr = sampleRate;
    this.sr = sr;
    this.cycle = Math.round(o.cycleSec * sr);
    this.seg = Math.round(this.cycle * 0.3);                       // zajtípusonként 3 perc / 10 perc
    this.ramp = Math.max(1, Math.min(Math.round(5 * sr), Math.floor(this.seg / 2)));
    this.fadeLen = Math.max(1, Math.round(o.fadeSec * sr));
    this.total = Math.round(o.durationSec * sr);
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
    const b = this.b;   // rózsaszín (Paul Kellet, egyszerűsített)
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
/** Lágy csúcskorlát: a térd (a plafon 70%-a) alatt érintetlen, fölötte simán közelít a plafonhoz (nincs kemény vágás). */
function softLimit(v, peak) {
  const k = 0.7 * peak, a = Math.abs(v);
  if (a <= k) return v;
  return Math.sign(v) * (k + (peak - k) * Math.tanh((a - k) / (peak - k)));
}
function hpCoeffs(fc, sr, q) {
  const w0 = 2 * Math.PI * fc / sr, cw = Math.cos(w0), al = Math.sin(w0) / (2 * q), a0 = 1 + al;
  return { b0: (1 + cw) / 2 / a0, b1: -(1 + cw) / a0, b2: (1 + cw) / 2 / a0, a1: -2 * cw / a0, a2: (1 - al) / a0 };
}
/** Egy zajtípus RMS-e a szűrés után (1 mp, rögzített mag): ebből a szint-együtthatója. */
function calibrate(type, hc, sr) {
  const n = new Noise(type, 12345), h1 = new Biquad(hc), h2 = new Biquad(hc);
  let s = 0;
  for (let i = 0; i < sr; i++) { const y = h2.process(h1.process(n.next())); s += y * y; }
  return Math.sqrt(s / sr);
}
registerProcessor('burn-in', BurnInProcessor);
`;

function normBand(b, i) {
  const colorPalette = ["#6FB7FF", "#F07178", "#F2A65A", "#5ED6A0", "#A99CFF", "#E3B66B", "#4FD1C5", "#FF9E7A", "#8FB8FF"];
  const legacy = typeof b.type === "string";
  return {
    id: i + 1,
    type: legacy ? (LEGACY_TYPES[b.type] || 1) : Math.max(0, Math.min(11, b.type | 0)),
    mode: legacy ? 6 : Math.max(0, Math.min(6, (b.mode === undefined ? 0 : b.mode) | 0)),   // régi RBJ sávok: APO (DR)
    slope: legacy ? 0 : Math.max(0, Math.min(3, (b.slope || 0) | 0)),
    freq: +b.freq, gain: +b.gain, q: +b.q,
    width: b.width === undefined ? 4.0 : +b.width,
    color: colorPalette[i % colorPalette.length]
  };
}

function evalBiquad(flt, f, sr = 48000 * Math.max(1, [1, 2, 3, 4, 6, 8][currentDecramp] || 1)) {
  if ((flt.type === 2 || flt.type === 4) && (flt.mode === 2 || flt.mode === 3)) {
    const order = 2 * (Math.max(0, Math.min(3, flt.slope | 0)) + 1);
    const k = 1 / (1 + Math.max(0, +flt.q || 0));
    let re = 1, im = 0;
    for (let j = 0; j < order; j += 2) {
      const th = ((j + 1) * Math.PI / 2) / order;
      const ts = Math.sin(th), tc = Math.cos(th);
      const kf = ts * ts + k * k * tc * tc;
      // Egy szakasz: APO módú (egyetlen RBJ biquad) sáv, így a hívás alább, az egyszakaszos ágon fut
      const sec = {
        type: flt.type, mode: 6, slope: 0, gain: 0,
        freq: flt.type === 2 ? flt.freq / Math.sqrt(kf) : flt.freq * Math.sqrt(kf),
        q: Math.sqrt(kf) / (2 * k * tc)
      };
      const h = evalBiquad(sec, f, sr);
      const nr = re * h.re - im * h.im, ni = re * h.im + im * h.re;
      re = nr; im = ni;
    }
    return { re, im, phase: Math.atan2(im, re) };
  }
  const w0 = 2 * Math.PI * flt.freq / sr;
  const cos_w0 = Math.cos(w0);
  const sin_w0 = Math.sin(w0);
  const alpha = sin_w0 / (2 * Math.max(0.05, flt.q));
  const A = Math.pow(10, flt.gain / 40);

  let b0, b1, b2, a0, a1, a2;
  if (flt.type === 1 || flt.type === 7) {
    b0 = 1 + alpha * A; b1 = -2 * cos_w0; b2 = 1 - alpha * A;
    a0 = 1 + alpha / A; a1 = -2 * cos_w0; a2 = 1 - alpha / A;
  } else if (flt.type === 3) {
    const two_sqrt = 2 * Math.sqrt(A) * alpha;
    b0 = A * ((A + 1) + (A - 1) * cos_w0 + two_sqrt);
    b1 = -2 * A * ((A - 1) + (A + 1) * cos_w0);
    b2 = A * ((A + 1) + (A - 1) * cos_w0 - two_sqrt);
    a0 = (A + 1) - (A - 1) * cos_w0 + two_sqrt;
    a1 = 2 * ((A - 1) - (A + 1) * cos_w0);
    a2 = (A + 1) - (A - 1) * cos_w0 - two_sqrt;
  } else if (flt.type === 5) {
    const two_sqrt = 2 * Math.sqrt(A) * alpha;
    b0 = A * ((A + 1) - (A - 1) * cos_w0 + two_sqrt);
    b1 = 2 * A * ((A - 1) - (A + 1) * cos_w0);
    b2 = A * ((A + 1) - (A - 1) * cos_w0 - two_sqrt);
    a0 = (A + 1) + (A - 1) * cos_w0 + two_sqrt;
    a1 = -2 * ((A - 1) + (A + 1) * cos_w0);
    a2 = (A + 1) + (A - 1) * cos_w0 - two_sqrt;
  } else if (flt.type === 4) {
    b0 = (1 - cos_w0) / 2; b1 = 1 - cos_w0; b2 = (1 - cos_w0) / 2;
    a0 = 1 + alpha; a1 = -2 * cos_w0; a2 = 1 - alpha;
  } else if (flt.type === 2) {
    b0 = (1 + cos_w0) / 2; b1 = -(1 + cos_w0); b2 = (1 + cos_w0) / 2;
    a0 = 1 + alpha; a1 = -2 * cos_w0; a2 = 1 - alpha;
  } else {
    return { re: 1, im: 0, phase: 0 };
  }

  const w = 2 * Math.PI * f / sr;
  const z1_re = Math.cos(-w), z1_im = Math.sin(-w);
  const z2_re = Math.cos(-2 * w), z2_im = Math.sin(-2 * w);

  const num_re = (b0/a0) + (b1/a0) * z1_re + (b2/a0) * z2_re;
  const num_im = (b1/a0) * z1_im + (b2/a0) * z2_im;
  const den_re = 1 + (a1/a0) * z1_re + (a2/a0) * z2_re;
  const den_im = (a1/a0) * z1_im + (a2/a0) * z2_im;

  const den_mag2 = den_re * den_re + den_im * den_im;
  const h_re = (num_re * den_re + num_im * den_im) / den_mag2;
  const h_im = (num_im * den_re - num_re * den_im) / den_mag2;
  return { re: h_re, im: h_im, phase: Math.atan2(h_im, h_re) };
}

function curvePeakDbFor(list) {
  let peak = -Infinity;
  const N = 600;
  for (let i = 0; i <= N; i++) {
    const f = Math.pow(10, Math.log10(20) + (Math.log10(20000) - Math.log10(20)) * i / N);
    let tot_re = 1, tot_im = 0;
    for (let flt of list) {
      const h = evalBiquad(flt, f);
      const nr = tot_re * h.re - tot_im * h.im;
      const ni = tot_re * h.im + tot_im * h.re;
      tot_re = nr; tot_im = ni;
    }
    const m = 20 * Math.log10(Math.max(1e-4, Math.hypot(tot_re, tot_im)));
    if (m > peak) peak = m;
  }
  return peak;
}

function computeRwPreampDb(bandsL, bandsR) {
  const peakOf = (list) => (typeof curvePeakDbFor === 'function' && Array.isArray(list) && list.length > 0)
    ? Math.max(0, curvePeakDbFor(list)) : 0;
  let maxPosEq = Math.max(peakOf(bandsL), peakOf(bandsR));
  if ((!bandsL || bandsL.length === 0) && (!bandsR || bandsR.length === 0)) {
    maxPosEq = (rwMeasuredData && typeof rwMeasuredData.recommended_preamp_db === 'number')
      ? Math.max(0, -rwMeasuredData.recommended_preamp_db) : 0;
  }
  // Ha az összegzett EQ-görbe csúcsa mindkét csatornán <= +0,05 dB (csak vágás), nincs szükség előerősítésre és tartalékra
  if (maxPosEq <= 0.05) return 0.0;
  const hEl = document.getElementById('rwHeadroomSlider');
  const hVal = hEl ? parseFloat(hEl.value) : -4.0;
  const margin = Number.isFinite(hVal) ? Math.abs(Math.min(0, hVal)) : 4.0;
  return Math.max(-36.0, Math.round(-(maxPosEq + margin) * 10) / 10);
}

function computeRwAbMidbandDeltaDb(bandsL, bandsR, preampDb) {
  const pre = Number.isFinite(preampDb) ? preampDb : 0.0;
  const avgOf = (list) => {
    const arr = Array.isArray(list) ? list : [];
    const N = 200;
    const logMin = Math.log10(200);
    const logMax = Math.log10(5000);
    let sum = 0.0;
    for (let i = 0; i <= N; i++) {
      const f = Math.pow(10, logMin + (logMax - logMin) * (i / N));
      let tot_re = 1, tot_im = 0;
      if (typeof evalBiquad === 'function') {
        for (const flt of arr) {
          const h = evalBiquad(flt, f);
          const nr = tot_re * h.re - tot_im * h.im;
          const ni = tot_re * h.im + tot_im * h.re;
          tot_re = nr; tot_im = ni;
        }
      }
      sum += 20 * Math.log10(Math.max(1e-4, Math.hypot(tot_re, tot_im)));
    }
    return (sum / (N + 1)) + pre;
  };
  if (Array.isArray(bandsR)) {
    return (avgOf(bandsL) + avgOf(bandsR)) / 2;
  }
  return avgOf(bandsL);
}

function drawRwCurves() {
  const canvas = document.getElementById('rwCurveCanvas');
  if (!canvas || !rwMeasuredData) return;
  const ctx = canvas.getContext('2d');
  const w = canvas.width, h = canvas.height;
  ctx.clearRect(0, 0, w, h);

  // Vonalak rácsa (20 Hz, 100 Hz, 1 kHz, 10 kHz, 0 dB)
  ctx.strokeStyle = '#2d2d35';
  ctx.lineWidth = 1;
  const midY = h / 2;
  ctx.beginPath();
  ctx.moveTo(0, midY); ctx.lineTo(w, midY);
  ctx.stroke();

  const freqs = rwMeasuredData.freqs || [];
  const measured = rwMeasuredData.measured_dbs || [];
  const target = rwMeasuredData.target_dbs || [];
  const bands = rwMeasuredData.bands || [];
  if (freqs.length === 0) return;

  function freqToX(f) {
    const minF = 20, maxF = 20000;
    return (Math.log10(f / minF) / Math.log10(maxF / minF)) * w;
  }
  function dbToY(val) {
    return midY - (val / 24.0) * (h / 2 - 10);
  }
  function strokeCurve(vals, color, lineWidth, dash) {
    if (!Array.isArray(vals) || vals.length !== freqs.length) return;
    ctx.strokeStyle = color;
    ctx.lineWidth = lineWidth;
    ctx.setLineDash(dash || []);
    ctx.beginPath();
    for (let i = 0; i < freqs.length; ++i) {
      const x = freqToX(freqs[i]);
      const y = dbToY(vals[i]);
      if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
    }
    ctx.stroke();
    ctx.setLineDash([]);
  }
  function computeCorrected(baseMeasured, bandList) {
    if (!Array.isArray(baseMeasured) || baseMeasured.length !== freqs.length) return null;
    if (typeof evalBiquad !== 'function') return null;
    const out = new Array(freqs.length);
    for (let i = 0; i < freqs.length; ++i) {
      const f = freqs[i];
      let tot_re = 1, tot_im = 0;
      for (const b of (bandList || [])) {
        const flt = { type: b.type || 1, freq: b.freq, gain: typeof b.gainDb === 'number' ? b.gainDb : (b.gain || 0), q: b.q || 1.0, mode: 0, slope: 0 };
        const hb = evalBiquad(flt, f);
        const nr = tot_re * hb.re - tot_im * hb.im;
        const ni = tot_re * hb.im + tot_im * hb.re;
        tot_re = nr; tot_im = ni;
      }
      const eqDb = 20 * Math.log10(Math.max(1e-4, Math.hypot(tot_re, tot_im)));
      out[i] = baseMeasured[i] + eqDb;
    }
    return out;
  }

  const splitActive = isRwSplitModeActive() &&
                      Array.isArray(rwMeasuredData.measured_left_dbs) &&
                      Array.isArray(rwMeasuredData.measured_right_dbs);

  if (splitActive) {
    // 1. Mért görbék csatornánként (L: kékes, R: narancsos, vékonyabb)
    strokeCurve(rwMeasuredData.measured_left_dbs, '#7aa7d9', 1.5, [2, 2]);
    strokeCurve(rwMeasuredData.measured_right_dbs, '#f0a368', 1.5, [2, 2]);
    // 2. Célgörbe (kék szaggatott)
    strokeCurve(target, '#00aaff', 2, [4, 4]);
    // 3. Valós korrigált görbék csatornánként (L: zöld, R: arany)
    const corrL = computeCorrected(rwMeasuredData.measured_left_dbs, rwMeasuredData.bands_left);
    const corrR = computeCorrected(rwMeasuredData.measured_right_dbs, rwMeasuredData.bands_right);
    if (corrL) strokeCurve(corrL, '#00ff88', 2.2);
    if (corrR) strokeCurve(corrR, '#ffbe3b', 2.2);
  } else {
    // 1. Mért görbe (szürke)
    strokeCurve(measured, '#888899', 2);
    // 2. Célgörbe (kék)
    strokeCurve(target, '#00aaff', 2, [4, 4]);
    // 3. Valós korrigált eredménygörbe a kiszámolt szűrők átviteléből (zöld)
    if (bands.length > 0) {
      const corr = computeCorrected(measured, bands);
      if (corr) strokeCurve(corr, '#00ff88', 2.5);
    }
  }
}
