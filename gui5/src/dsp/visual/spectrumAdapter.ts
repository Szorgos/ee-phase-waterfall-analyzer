/**
 * Tiszta, tesztelhető spektrum-előfeldolgozás és gyűrűs előzménypuffer a „Látvány” nézethez.
 * - A motor 0–24 kHz-es (warped vagy log) sávjait leképezi a látványok 200 logaritmikus sávjára (25 Hz – 20 kHz).
 * - Képkockánként nulla memóriafoglalás (előre foglalt Float32Array pufferek).
 * - Alagút és Tölcsér gyűrű-leképezés: alul a mély, felül a magas; bal fél (x < 0) = bal csatorna, jobb fél (x > 0) = jobb csatorna.
 * - Globális fényerő-simító: a teljes kép fényereje másodpercenként háromnál többször nem ugorhat (nyugalom, nincs villogás).
 */
import { FS_MAX_HZ } from "@/dsp/freqAxis";

export const VIS_BINS = 200;
export const VIS_F_MIN = 25;
export const VIS_F_MAX = 20000;

/** A 200 logaritmikus sáv középfrekvenciái (Hz). */
export const VIS_FREQS: Float32Array = (() => {
  const arr = new Float32Array(VIS_BINS);
  const ratio = VIS_F_MAX / VIS_F_MIN;
  for (let i = 0; i < VIS_BINS; i++) {
    arr[i] = VIS_F_MIN * Math.pow(ratio, i / (VIS_BINS - 1));
  }
  return arr;
})();

/**
 * A 200 sáv magas-kiemelő dőlése: +3 dB/oktáv 100 Hz-től. A motor sávonként a csúcsot küldi, nem a sáv összegét, ezért a
 * látványterv 1,6 dB/oktávjánál több kell, hogy a magas hangok is látszódjanak.
 */
const VIS_TILT_NORM: Float32Array = (() => {
  const arr = new Float32Array(VIS_BINS);
  for (let i = 0; i < VIS_BINS; i++) {
    arr[i] = (3 * Math.log2(VIS_FREQS[i]! / 100)) / 90;
  }
  return arr;
})();

/** 7 pontos térbeli Gauss-simító mag (sigma = 1,2, látványterv). */
const GAUSS_KERNEL: Float32Array = (() => {
  const k = new Float32Array(7);
  let sum = 0;
  for (let i = -3; i <= 3; i++) {
    const v = Math.exp(-0.5 * (i / 1.2) * (i / 1.2));
    k[i + 3] = v;
    sum += v;
  }
  for (let i = 0; i < 7; i++) k[i] = k[i]! / sum;
  return k;
})();

export interface VisualRemapTable {
  key: string;
  i0: Uint16Array;
  i1: Uint16Array;
  w1: Float32Array;
}

/** Előre kiszámított leképezési tábla a motor spektrumsávjaiból a 200 látványsávra. */
export function buildVisualRemapTable(
  srcLen: number,
  srcF0: number | undefined,
  prev: VisualRemapTable | null = null
): VisualRemapTable {
  const key = `${srcLen}|${srcF0 ?? "log"}`;
  if (prev && prev.key === key) return prev;
  const i0 = prev?.i0 ?? new Uint16Array(VIS_BINS);
  const i1 = prev?.i1 ?? new Uint16Array(VIS_BINS);
  const w1 = prev?.w1 ?? new Float32Array(VIS_BINS);
  const hasWarp = typeof srcF0 === "number" && srcF0 > 0;
  const warpSpan = hasWarp ? Math.log1p(FS_MAX_HZ / srcF0!) : 1;
  const logMin = Math.log10(10);
  const logSpan = Math.log10(FS_MAX_HZ) - logMin;

  for (let b = 0; b < VIS_BINS; b++) {
    const f = VIS_FREQS[b]!;
    const uSrc = hasWarp
      ? Math.log1p(Math.min(FS_MAX_HZ, Math.max(0, f)) / srcF0!) / warpSpan
      : (Math.log10(Math.min(FS_MAX_HZ, Math.max(10, f))) - logMin) / logSpan;
    const pos = Math.max(0, uSrc * srcLen - 0.5);
    const lo = Math.min(srcLen - 1, Math.floor(pos));
    const hi = Math.min(srcLen - 1, lo + 1);
    i0[b] = lo;
    i1[b] = hi;
    w1[b] = Math.max(0, Math.min(1, pos - lo));
  }
  return { key, i0, i1, w1 };
}

/** A vizuális tartomány 40 dB (a 90 dB-es skálán), és a kezdeti csúcsszint (-11 dBFS). */
const LEVEL_SPAN = 40 / 90;
export const LEVEL_REF_DEFAULT = 0.88;

/** A sávok legnagyobb, magas-kiemelt szintje (a LevelReference bemenete). */
export function peakTiltedLevel(src: readonly number[], table: VisualRemapTable): number {
  let peak = 0;
  for (let b = 0; b < VIS_BINS; b++) {
    const a = src[table.i0[b]!] ?? 0;
    const raw = a + ((src[table.i1[b]!] ?? 0) - a) * table.w1[b]!;
    if (raw > 0.002 && raw + VIS_TILT_NORM[b]! > peak) peak = raw + VIS_TILT_NORM[b]!;
  }
  return peak;
}

/**
 * A zene mostani csúcsszintje: gyorsan felmegy, nagyon lassan ereszkedik. Így halk felvételnél is teljes a látvány, a
 * dallamon belüli halk és hangos részek különbsége viszont megmarad. A csendet nem nagyítja fel (alsó határ: -32 dBFS).
 * Minden csatorna ugyanazt a szintet kapja, ezért a bal és a jobb oldal aránya igaz marad.
 */
export class LevelReference {
  private value = LEVEL_REF_DEFAULT;

  step(peak: number, dtSec: number): number {
    const tau = peak > this.value ? 0.25 : 15;
    if (peak > 0) this.value += (peak - this.value) * (1 - Math.exp(-Math.max(0, dtSec) / tau));
    this.value = Math.max(0.64, Math.min(1.1, this.value));
    return this.value;
  }
}

/**
 * Egy csatorna sávjainak átvétele, dinamikaformálása (látványterv: 40 dB ablak, 1,35 hatvány),
 * időbeli simítása (gyors felfutás, lágy elhalás) és térbeli Gauss-simítása.
 */
export function processSpectrumBand(
  src: readonly number[],
  table: VisualRemapTable,
  scratch: Float32Array,
  smoothedState: Float32Array,
  out: Float32Array,
  decay: number,
  refHi = LEVEL_REF_DEFAULT
): void {
  const { i0, i1, w1 } = table;
  // 1. Átvétel + magas-kiemelés + 40 dB-es vizuális tartomány a zene mostani csúcsa alatt (refHi -> 1)
  for (let b = 0; b < VIS_BINS; b++) {
    const a = src[i0[b]!] ?? 0;
    const c = src[i1[b]!] ?? 0;
    const raw = a + (c - a) * w1[b]!;
    if (raw <= 0.002) {
      scratch[b] = 0;
      continue;
    }
    const tilted = raw + VIS_TILT_NORM[b]!; // a motor 0..1 értéke -90..0 dBFS
    const norm = Math.max(0, Math.min(1.05, (tilted - refHi + LEVEL_SPAN) / LEVEL_SPAN));
    scratch[b] = Math.pow(norm, 1.35);
  }

  // 2. Időbeli elhalás (gyors felfutás, lágy lecsengés)
  for (let b = 0; b < VIS_BINS; b++) {
    const prev = smoothedState[b]! * decay;
    const cur = scratch[b]!;
    const v = cur > prev ? cur : prev;
    smoothedState[b] = v;
  }

  // 3. 7 pontos térbeli Gauss-simítás (széleken ismételve)
  for (let b = 0; b < VIS_BINS; b++) {
    let acc = 0;
    for (let k = -3; k <= 3; k++) {
      const idx = b + k < 0 ? 0 : b + k >= VIS_BINS ? VIS_BINS - 1 : b + k;
      acc += smoothedState[idx]! * GAUSS_KERNEL[k + 3]!;
    }
    out[b] = acc;
  }
}

/**
 * Előre foglalt körpuffer a látványok időbeli előzményéhez (mono, bal és jobb csatorna).
 * Nincs tömb-allokáció új szelet beszúrásakor.
 */
export class VisualHistoryRing {
  readonly capacity: number;
  readonly bins: number;
  private head = 0;
  private filled = 0;
  /** Hány szelet került be eddig összesen: ebből minden szeletnek állandó sorszáma van */
  private count = 0;
  private readonly monoData: Float32Array;
  private readonly leftData: Float32Array;
  private readonly rightData: Float32Array;

  constructor(capacity: number, bins = VIS_BINS) {
    this.capacity = Math.max(2, capacity);
    this.bins = bins;
    this.monoData = new Float32Array(this.capacity * bins);
    this.leftData = new Float32Array(this.capacity * bins);
    this.rightData = new Float32Array(this.capacity * bins);
  }

  clear(): void {
    this.head = 0;
    this.filled = 0;
    this.monoData.fill(0);
    this.leftData.fill(0);
    this.rightData.fill(0);
  }

  /** Új időszelet beszúrása a gyűrű elejére. */
  push(mono: Float32Array, left: Float32Array, right: Float32Array): void {
    this.head = (this.head + 1) % this.capacity;
    const off = this.head * this.bins;
    this.monoData.set(mono, off);
    this.leftData.set(left, off);
    this.rightData.set(right, off);
    if (this.filled < this.capacity) this.filled++;
    this.count++;
  }

  /**
   * Egy sáv értékének kiolvasása `ageSteps` lépéssel korábbról (0 = legfrissebb), tört lépésnél lineáris interpolációval.
   */
  sampleChannel(channel: "mono" | "left" | "right", ageSteps: number, bin: number): number {
    if (this.filled === 0) return 0;
    const clamped = Math.max(0, Math.min(this.capacity - 1, ageSteps));
    const k0 = Math.floor(clamped);
    const k1 = Math.min(this.capacity - 1, k0 + 1);
    const frac = clamped - k0;
    const arr = channel === "left" ? this.leftData : channel === "right" ? this.rightData : this.monoData;
    const idx0 = ((this.head - k0 + this.capacity * 2) % this.capacity) * this.bins + bin;
    const v0 = k0 < this.filled ? arr[idx0]! : 0;
    if (frac <= 1e-5) return v0;
    const idx1 = ((this.head - k1 + this.capacity * 2) % this.capacity) * this.bins + bin;
    const v1 = k1 < this.filled ? arr[idx1]! : 0;
    return v0 + (v1 - v0) * frac;
  }

  /** Egy teljes szelet eltolása `ageSteps` (egész) lépéssel korábbról; -1 ha még nincs töltve. */
  sliceOffset(ageSteps: number): number {
    if (ageSteps < 0 || ageSteps >= this.filled || ageSteps >= this.capacity) return -1;
    return ((this.head - ageSteps + this.capacity * 2) % this.capacity) * this.bins;
  }

  /** Az eddig beérkezett szeletek száma; a legfrissebb sorszáma ennél eggyel kisebb. */
  total(): number {
    return this.count;
  }

  rawMono(): Float32Array {
    return this.monoData;
  }
  rawLeft(): Float32Array {
    return this.leftData;
  }
  rawRight(): Float32Array {
    return this.rightData;
  }

  /** Mély-impulzus (alsó 26 sáv átlaga) a Tölcsér enyhe lélegzéséhez (látványterv bpulzus). */
  bassPulse(): number {
    const off = this.sliceOffset(0);
    if (off < 0) return 0;
    let sum = 0;
    const n = Math.min(26, this.bins);
    for (let i = 0; i < n; i++) sum += this.monoData[off + i]!;
    return sum / n;
  }

  /** Igaz, ha a legutóbbi néhány szeletben érdemi jel van. */
  hasEnergy(threshold = 0.004): boolean {
    if (this.filled === 0) return false;
    const check = Math.min(this.filled, 8);
    for (let s = 0; s < check; s++) {
      const off = this.sliceOffset(s);
      if (off < 0) continue;
      for (let b = 0; b < this.bins; b += 4) {
        if (this.monoData[off + b]! > threshold) return true;
      }
    }
    return false;
  }
}

/**
 * Előre kiszámított gyűrűs szögek (2 * VIS_BINS pont) az Alagút és Tölcsér nézethez.
 * - Első fél (0 .. N-1): jobb oldal (cos(th) >= 0, x >= 0), alulról (-pi/2) felfelé (+pi/2) = jobb csatorna (R)
 * - Második fél (N .. 2N-1): bal oldal (cos(th) <= 0, x <= 0), felülről (+pi/2) lefelé (+3pi/2) = bal csatorna (L) fordítva
 * Így alul a mély, felül a magas; bal fél = bal csatorna, jobb fél = jobb csatorna.
 */
export const RING_POINTS = VIS_BINS * 2;
export const RING_COS = new Float32Array(RING_POINTS);
export const RING_SIN = new Float32Array(RING_POINTS);
export const RING_EDGE_WEIGHT = new Float32Array(RING_POINTS);
/** A gyűrű pontjainak hangmagassága 0..1 (alul a mély, felül a magas). */
export const RING_U = new Float32Array(RING_POINTS);

(() => {
  for (let i = 0; i < VIS_BINS; i++) {
    const f = i / (VIS_BINS - 1);
    const thR = -Math.PI / 2 + f * Math.PI * 0.985 + 0.024;
    const thL = Math.PI / 2 + f * Math.PI * 0.985 + 0.024;
    RING_COS[i] = Math.cos(thR);
    RING_SIN[i] = Math.sin(thR);
    RING_EDGE_WEIGHT[i] = Math.min(1, (1 - f) / 0.1);
    RING_U[i] = f;

    const j = VIS_BINS + i;
    RING_COS[j] = Math.cos(thL);
    RING_SIN[j] = Math.sin(thL);
    RING_EDGE_WEIGHT[j] = Math.min(1, f / 0.1);
    RING_U[j] = 1 - f;
  }
})();

/**
 * Egy gyűrűs szelet értékeinek feltöltése bal és jobb csatornából (`out` hossza RING_POINTS).
 * Az első fél (x >= 0) a jobb csatorna (alulról felfelé), a második fél (x <= 0) a bal csatorna (felülről lefelé).
 */
export function fillRingSlice(
  left: Float32Array,
  leftOff: number,
  right: Float32Array,
  rightOff: number,
  out: Float32Array
): void {
  if (leftOff < 0 || rightOff < 0) {
    out.fill(0);
    return;
  }
  for (let i = 0; i < VIS_BINS; i++) {
    out[i] = right[rightOff + i]! * RING_EDGE_WEIGHT[i]!;
    out[VIS_BINS + i] = left[leftOff + (VIS_BINS - 1 - i)]! * RING_EDGE_WEIGHT[VIS_BINS + i]!;
  }
}

/**
 * Globális fényerő-simító a villogás elkerülésére (legfeljebb 3 ugrás / másodperc szabály).
 * A bemeneti energiaszintet lassú, 1,5 Hz-es aluláteresztővel simítja és sebességkorláttal fogja meg.
 */
export class CalmBrightnessLimiter {
  private value = 1.0;

  reset(initial = 1.0): void {
    this.value = initial;
  }

  /**
   * Következő simított fényerő-szorzó (0.65 .. 1.15).
   * @param target nyers célfényerő
   * @param dtSec eltelt idő másodpercben
   */
  step(target: number, dtSec: number): number {
    const clampedTarget = Math.max(0.65, Math.min(1.15, target));
    const dt = Math.max(0, Math.min(0.1, dtSec));
    // Aluláteresztő: időállandó ~0,35 s (kb. 0,45 Hz, jóval 3 Hz alatt -> garantáltan villogásmentes)
    const alpha = 1 - Math.exp(-dt / 0.35);
    const maxDelta = 0.6 * dt;
    const diff = (clampedTarget - this.value) * alpha;
    const limited = Math.max(-maxDelta, Math.min(maxDelta, diff));
    this.value += limited;
    return this.value;
  }

  current(): number {
    return this.value;
  }
}
