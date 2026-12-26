/**
 * Porózus hangelnyelő réteg (kőzetgyapot, üveggyapot, hab), mögötte tetszőleges légréssel és merev fallal.
 *
 * Miki (1990) egyetlen anyagparaméteres modellje; X = f / σ, σ az áramlási ellenállás (Pa·s/m²), időfüggés e^{+jωt}:
 *
 *   Z / Z0 = 1 + 0,070·X^−0,632 − j·0,107·X^−0,632
 *   k / k0 = 1 + 0,109·X^−0,618 − j·0,160·X^−0,618
 *
 * Forrás: Y. Miki, „Acoustical properties of porous materials – Modifications of Delany-Bazley models”,
 * J. Acoust. Soc. Jpn. (E) 11(1), 19–24 (1990), doi:10.1250/ast.11.19.
 *
 * - A modellt kb. 0,01 < X < 1 között szokás használni (12 000 Pa·s/m²-nél 120 Hz – 12 kHz); ezen kívül a görbe
 *   kiterjesztés, nem adat.
 * - Végtelen kiterjedésű réteget számol: a panel szélén elhajló hang, a keret és a huzat nincs benne.
 * - Számítás, nem mérés. A modul nem tud a szobáról és a felületről, ezért más tárgyhoz (bútorhoz) is használható.
 */
import { SPEED_OF_SOUND } from "@/dsp/roomModes";

export type AbsorberMaterial = "rockwool" | "glasswool" | "foam";

/**
 * Áramlási ellenállás (Pa·s/m²). Kerek, jellemző értékek, nem egy termék adatai.
 *
 * - Kőzetgyapot és üveggyapot: 15–50 kg/m³ sűrűségnél 5 000–15 000 Pa·s/m² a szokásos tartomány (D. Mašović, „Room
 *   Acoustics (lecture notes)”, arXiv:2111.01900, 8.1. táblázat). A két érték ezen belül választott, kerek szám.
 * - Hab: nyilvános, megbízható forrást nem találtunk; a 10 500 jellemzőnek feltételezett érték.
 */
export const FLOW_RESISTIVITY: Record<AbsorberMaterial, number> = {
  rockwool: 12000,
  glasswool: 7000,
  foam: 10500,
};

export interface AbsorberLayer {
  /** Áramlási ellenállás (Pa·s/m²). */
  flowResistivity: number;
  /** A réteg vastagsága (m). */
  thickness: number;
  /** Légrés a réteg és a merev fal között (m). */
  airGap: number;
}

type Complex = readonly [re: number, im: number];

const add = (a: Complex, b: Complex): Complex => [a[0] + b[0], a[1] + b[1]];
const mul = (a: Complex, b: Complex): Complex => [a[0] * b[0] - a[1] * b[1], a[0] * b[1] + a[1] * b[0]];
const div = (a: Complex, b: Complex): Complex => {
  const n = b[0] * b[0] + b[1] * b[1];
  return [(a[0] * b[0] + a[1] * b[1]) / n, (a[1] * b[0] - a[0] * b[1]) / n];
};
/** A négyzetgyök csillapodó ága: a képzetes része nem pozitív (e^{+jωt}). */
const sqrtDecaying = ([re, im]: Complex): Complex => {
  const r = Math.hypot(re, im);
  const a = Math.sqrt(Math.max(0, (r + re) / 2));
  const b = Math.sqrt(Math.max(0, (r - re) / 2));
  return im > 0 ? [-a, -b] : [a, -b];
};
/** j·tan(z); nagy csillapításnál (vastag réteg, magas hang) sem csordul túl. */
const jTan = ([re, im]: Complex): Complex => {
  if (Math.abs(im) > 20) return [im < 0 ? 1 : -1, 0];
  const n = Math.cos(2 * re) + Math.cosh(2 * im);
  return [-Math.sinh(2 * im) / n, Math.sin(2 * re) / n];
};

/**
 * Az elnyelt energia aránya (0…1) `freq` Hz-en. `cosAngle`: a beesési szög koszinusza a merőlegestől mérve
 * (1 = merőleges). Vastagság nélkül, illetve a fallal párhuzamosan haladó hangnál 0.
 */
export function absorption(layer: AbsorberLayer, freq: number, cosAngle = 1): number {
  const { flowResistivity, thickness, airGap } = layer;
  if (!(thickness > 0) || !(freq > 0) || !(flowResistivity > 0) || !(cosAngle > 0)) return 0;
  const cos = Math.min(cosAngle, 1);
  const x = freq / flowResistivity;
  const k0 = (2 * Math.PI * freq) / SPEED_OF_SOUND;
  const a = x ** -0.632;
  const b = x ** -0.618;
  const z: Complex = [1 + 0.07 * a, -0.107 * a];
  const k: Complex = [k0 * (1 + 0.109 * b), -k0 * 0.16 * b];
  // a rétegre merőleges hullámszám: a fal menti összetevő a rétegben ugyanaz, mint a levegőben
  const kn = sqrtDecaying(add(mul(k, k), [-k0 * k0 * (1 - cos * cos), 0]));
  const zn = div(mul(z, k), kn);
  const t = jTan([kn[0] * thickness, kn[1] * thickness]);
  let surface: Complex;
  if (airGap > 0) {
    // a légrés admittanciája (j·tan·cos): a félhullámos légrésnél (tan = 0) is véges, a merev falnál 0
    const gap: Complex = [0, cos * Math.tan(k0 * cos * airGap)];
    surface = mul(zn, div(add([1, 0], mul(mul(zn, gap), t)), add(mul(zn, gap), t)));
  } else {
    surface = div(zn, t);
  }
  const zc: Complex = [surface[0] * cos, surface[1] * cos];
  const r = div(add(zc, [-1, 0]), add(zc, [1, 0]));
  return Math.min(Math.max(1 - r[0] * r[0] - r[1] * r[1], 0), 1);
}

/** Az elnyelés átlaga egy oktávon a `center` körül (logaritmikusan egyenletes lépésekkel). */
export function octaveAbsorption(layer: AbsorberLayer, center: number, cosAngle = 1): number {
  const N = 24;
  let sum = 0;
  for (let i = 0; i < N; i++) sum += absorption(layer, center * 2 ** ((i + 0.5) / N - 0.5), cosAngle);
  return sum / N;
}

/** Ennyit változik (dB) a visszavert hang szintje a `center` körüli oktávban; legfeljebb −20 dB, mert ott a modell már nem megbízható. */
export function reflectionChangeDb(layer: AbsorberLayer, center: number, cosAngle = 1): number {
  return 10 * Math.log10(Math.max(0.01, 1 - octaveAbsorption(layer, center, cosAngle)));
}

/** Az elnyelés minden irányból egyszerre érkező hangra (Paris-féle átlag: ∫ α(θ)·sin 2θ dθ), oktávsávban. */
export function diffuseAbsorption(layer: AbsorberLayer, center: number): number {
  const N = 12;
  let sum = 0;
  for (let i = 0; i < N; i++) sum += octaveAbsorption(layer, center, Math.sqrt((i + 0.5) / N));
  return sum / N;
}

/** Ekkora elnyeléstől mondjuk, hogy a panel jól hathat. */
export const GOOD_ABSORPTION = 0.8;

export interface AbsorptionCurve {
  freqs: number[];
  values: number[];
  /** Itt éri el először a `GOOD_ABSORPTION` értéket (Hz); `null`, ha sehol. */
  goodFrom: number | null;
  /** E fölött végig eléri; hamis, ha feljebb visszaesik (vékony réteg nagy légréssel). */
  steady: boolean;
}

/** Az elnyelési görbe 20 Hz és 20 kHz között, 1/24 oktávonként. */
export function absorptionCurve(layer: AbsorberLayer, cosAngle = 1): AbsorptionCurve {
  const n = Math.round(24 * Math.log2(1000));
  const freqs = Array.from({ length: n + 1 }, (_, i) => 20 * 1000 ** (i / n));
  const values = freqs.map((f) => absorption(layer, f, cosAngle));
  const from = values.findIndex((v) => v >= GOOD_ABSORPTION);
  return {
    freqs,
    values,
    goodFrom: from < 0 ? null : freqs[from]!,
    steady: from >= 0 && values.slice(from).every((v) => v >= GOOD_ABSORPTION),
  };
}
