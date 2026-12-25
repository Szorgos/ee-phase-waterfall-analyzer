/**
 * A zene ütemének becslése a mélyek erősödéseiből (önhasonlóság 60 és 180 BPM között), a csövek forgásához.
 * Csak akkor ad értéket, ha az ütem tisztán hallatszik és néhány másodpercig ugyanaz; különben 0.
 */
const STEPS = 270; // 9 mp, 30 lépés/mp
const BPM_MIN = 60;
const BPM_MAX = 180;
const MIN_CONFIDENCE = 0.2;

export class BeatEstimator {
  private readonly ring = new Float32Array(STEPS);
  private readonly line = new Float32Array(STEPS);
  private head = 0;
  private filled = 0;
  private sinceCalc = 0;
  private candidate = 0;
  private agree = 0;
  private value = 0;
  /** Kihagyások száma; kb. 2,5 mp alatt egy felejtődik el */
  private strain = 0;

  /** A legutóbbi biztos ütem (BPM), vagy 0. Ha a gép túl ritkán rajzol, az ütem nem mérhető: ilyenkor is 0. */
  bpm(): number {
    return this.strain > 3 ? 0 : this.value;
  }

  /** Kimaradt lépések (lassú gép, elakadás): az idő halad, új erősödés nincs. Hosszú kihagyás után elölről kezd. */
  skip(steps: number): void {
    this.strain = Math.min(6, this.strain + 1);
    if (steps >= STEPS / 2) {
      this.ring.fill(0);
      this.filled = 0;
      return;
    }
    for (let i = 0; i < steps; i++) {
      this.ring[this.head] = 0;
      this.head = (this.head + 1) % STEPS;
      if (this.filled < STEPS) this.filled++;
    }
  }

  /** @param onset a mélyek erősödése ebben a lépésben (>= 0) */
  push(onset: number, stepsPerSec: number): void {
    this.ring[this.head] = Number.isFinite(onset) ? Math.max(0, onset) : 0;
    this.head = (this.head + 1) % STEPS;
    if (this.filled < STEPS) this.filled++;
    this.strain = Math.max(0, this.strain - 1 / (2.5 * stepsPerSec));
    if (++this.sinceCalc < stepsPerSec / 2 || this.filled < stepsPerSec * 5) return;
    this.sinceCalc = 0;
    this.settle(this.estimate(stepsPerSec));
  }

  /** Új ütem csak háromszori egyezés után; kiesésnél a régi még 5 mp-ig marad. */
  private settle(next: number): void {
    if (next <= 0) {
      this.agree--;
      if (this.agree < -10) {
        this.value = 0;
        this.candidate = 0;
        this.agree = 0;
      }
      return;
    }
    if (this.candidate <= 0 || Math.abs(next / this.candidate - 1) >= 0.04) {
      this.candidate = next;
      this.agree = 1;
      return;
    }
    this.agree = Math.min(12, Math.max(0, this.agree) + 1);
    this.candidate += (next - this.candidate) * 0.3;
    if (this.agree >= 3) this.value = this.candidate;
  }

  private estimate(stepsPerSec: number): number {
    const n = this.filled;
    let mean = 0;
    for (let i = 0; i < n; i++) {
      this.line[i] = this.ring[(this.head - n + i + STEPS) % STEPS]!;
      mean += this.line[i]!;
    }
    mean /= n;
    let energy = 0;
    for (let i = 0; i < n; i++) {
      this.line[i] = this.line[i]! - mean;
      energy += this.line[i]! * this.line[i]!;
    }
    if (energy < 1e-6) return 0;
    const corr = (lag: number): number => {
      const k = Math.floor(lag);
      const f = lag - k;
      if (k + 1 >= n) return 0;
      let s = 0;
      for (let i = 0; i + k + 1 < n; i++) s += this.line[i]! * (this.line[i + k]! * (1 - f) + this.line[i + k + 1]! * f);
      return (s / energy) * (n / (n - k));
    };
    let best = 0;
    let bestScore = 0;
    for (let bpm = BPM_MIN; bpm <= BPM_MAX; bpm++) {
      const lag = (60 / bpm) * stepsPerSec;
      const c = 0.45 * corr(lag) + 0.35 * corr(2 * lag) + 0.2 * corr(4 * lag);
      // A fél és a dupla tempó közül a középső (kb. 105 BPM) felé húz
      const score = c * Math.exp(-0.5 * Math.pow(Math.log2(bpm / 105) / 0.9, 2));
      if (score > bestScore) {
        bestScore = score;
        best = c >= MIN_CONFIDENCE ? bpm : 0;
      }
    }
    return best;
  }
}

/** Egy fordulat ideje az ütemből: 16 ütés, gyors zenénél 32, így mindig nyugodt (8–16 mp). */
export function turnSecForBpm(bpm: number): number {
  const sec = (16 * 60) / bpm;
  return sec < 8 ? sec * 2 : sec;
}
