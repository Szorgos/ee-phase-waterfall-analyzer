/**
 * Frakcionális oktáv simítás energiaspektrumon (J4b): a motor `include/room/smoothing.hpp` `smoothSpectrum`
 * függvényének TS-portja, a `null` / nem véges pontok kezelésével (az FDW görbéhez).
 *
 * A megjelenítés simítására szolgál; a korrekció számítását nem érinti.
 */

/** A megjelenítési simítás választható fokozatai a Mérés nézet fejlécében. */
export type DisplaySmoothing = "none" | "12" | "6" | "3" | "var";

export const DISPLAY_SMOOTHING_VALUES: readonly DisplaySmoothing[] = ["none", "12", "6", "3", "var"] as const;

/** A megjelenítési simítás fokozatának átváltása a motor `octaveFraction` paraméterére (`0` = nincs, `-1` = változó). */
export function smoothingToFraction(mode: DisplaySmoothing): number {
  switch (mode) {
    case "none":
      return 0;
    case "12":
      return 12;
    case "6":
      return 6;
    case "3":
      return 3;
    case "var":
      return -1;
  }
}

/** A log-frekvenciás rács átlagos sűrűsége (pont/oktáv); 0, ha a rácsból nem állapítható meg. */
export function gridPointsPerOctave(f: readonly number[]): number {
  const n = f.length;
  if (n < 2) return 0;
  const lo = f[0]!;
  const hi = f[n - 1]!;
  if (!(lo > 0) || !(hi > lo)) return 0;
  return (n - 1) / Math.log2(hi / lo);
}

/**
 * Igaz, ha a fokozat ezen a rácson érdemben simít (J4 élő próba, H1): a háromszögablak fél szélessége legalább
 * 1,25 rácslépés, vagyis a szomszéd pont súlya legalább 0,2. A 24 pont/oktávos frekvenciamenet-rácson az 1/12
 * ablaka (±1/24 oktáv) éppen egy lépés, a szomszéd súlya 0, ezért ott a görbe gyakorlatilag nem változik.
 * A „Nincs” és a „Változó” mindig választható.
 */
export function smoothingHasEffect(f: readonly number[], mode: DisplaySmoothing): boolean {
  const fraction = smoothingToFraction(mode);
  if (fraction <= 0) return true;
  const ppo = gridPointsPerOctave(f);
  if (ppo <= 0) return true;
  return ppo / (2 * fraction) >= 1.25;
}

/** A ténylegesen alkalmazott fokozat: ami ezen a rácson nem simít érdemben, az „Nincs”-ként jelenik meg. */
export function effectiveDisplaySmoothing(f: readonly number[], mode: DisplaySmoothing): DisplaySmoothing {
  return smoothingHasEffect(f, mode) ? mode : "none";
}

/**
 * Frakcionális oktáv simítás (teljesítményátlag + háromszögsúly log2-frekvencián), a motor `smoothSpectrum`-ával azonos képlettel.
 * - `octaveFraction === 0`: másolat (nincs simítás).
 * - `octaveFraction < 0` (pl. `-1`): változó simítás (200 Hz alatt 1/24 oktáv, 2 kHz fölött 1/3 oktáv, közte logaritmikus átmenet).
 * - `null` vagy nem véges bemeneti pont nem számít bele a szomszédok átlagába, és a kimenetben is `null` marad.
 */
export function smoothSpectrum(f: readonly number[], db: readonly number[], octaveFraction: number): number[];
export function smoothSpectrum(
  f: readonly number[],
  db: ReadonlyArray<number | null>,
  octaveFraction: number
): Array<number | null>;
export function smoothSpectrum(
  f: readonly number[],
  db: ReadonlyArray<number | null>,
  octaveFraction: number
): Array<number | null> {
  const n = Math.min(f.length, db.length);
  if (n === 0) return [];

  if (octaveFraction === 0) {
    const copy: Array<number | null> = new Array(n);
    for (let i = 0; i < n; i++) {
      const v = db[i];
      copy[i] = typeof v === "number" && Number.isFinite(v) ? v : null;
    }
    return copy;
  }

  const variable = octaveFraction < 0;
  const fixedFactor = variable ? 1.0 : Math.pow(2.0, 1.0 / (2.0 * octaveFraction));

  // Lineáris energiák és érvényességi maszk előkészítése (a null / nem véges pont kimarad)
  const power = new Float64Array(n);
  const valid = new Uint8Array(n);
  for (let i = 0; i < n; i++) {
    const v = db[i];
    const freq = f[i];
    if (typeof v === "number" && Number.isFinite(v) && typeof freq === "number" && Number.isFinite(freq) && freq > 0) {
      valid[i] = 1;
      power[i] = Math.pow(10.0, v / 10.0);
    }
  }

  const out: Array<number | null> = new Array(n);
  const ln10 = Math.log(10.0);

  for (let i = 0; i < n; i++) {
    if (!valid[i]) {
      out[i] = null;
      continue;
    }
    const f0 = f[i]!;
    let factor = fixedFactor;
    if (variable) {
      // 200 Hz alatt 1/24 oktáv, 2 kHz fölött 1/3 oktáv, közte sima logaritmikus átmenet
      let octWidth: number;
      if (f0 <= 200.0) {
        octWidth = 1.0 / 24.0;
      } else if (f0 >= 2000.0) {
        octWidth = 1.0 / 3.0;
      } else {
        const t = Math.log(f0 / 200.0) / ln10;
        octWidth = (1.0 / 24.0) * Math.pow(8.0, t);
      }
      factor = Math.pow(2.0, octWidth * 0.5);
    }
    const fMin = f0 / factor;
    const fMax = f0 * factor;
    const maxDist = Math.log2(factor);

    let sumPower = 0.0;
    let sumWeights = 0.0;

    for (let k = 0; k < n; k++) {
      if (!valid[k]) continue;
      const fk = f[k]!;
      if (fk >= fMin && fk <= fMax) {
        // Háromszög simító súly log2-frekvencián
        const dist = Math.abs(Math.log2(fk / f0));
        const w = maxDist > 1e-12 ? Math.max(0.0, 1.0 - dist / maxDist) : 1.0;
        sumPower += power[k]! * w;
        sumWeights += w;
      }
    }

    if (sumWeights > 1e-12) {
      const avgPower = sumPower / sumWeights;
      out[i] = 10.0 * Math.log10(Math.max(1e-12, avgPower));
    } else {
      out[i] = db[i]!;
    }
  }

  return out;
}
