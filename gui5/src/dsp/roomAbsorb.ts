/**
 * Szobarajz: hol érkezik a hallgatóhoz a legtöbb korai visszavert hang, és mennyit venne el belőle egy adott anyag.
 *
 * A foltokat a `roomRays.ts` számolja a beállított helyekre. Itt csak összegezzük őket: a legerősebb foltok köré egy
 * panelnyi terület kerül. Elrendezést nem keres, bútort és hangfalat nem mozgat; a hatást a felhasználó által
 * választott helyre és anyagra számolja ki.
 */
import { diffuseAbsorption } from "@/dsp/porousAbsorber";
import { RAY_BANDS, type RayFace, type RayRun, type RayScene, type Treatment } from "@/dsp/roomRays";

const B = RAY_BANDS.length;

/** A választható hangtartományok: a sávok sorszámai. */
export const HEAT_RANGES = { low: [1, 2], mid: [3, 4], high: [5, 6] } as const;
export type HeatRange = keyof typeof HEAT_RANGES;

/** Egy hely mérete (m): ekkora területet összegzünk egy folt köré. */
export const SPOT = { width: 1, height: 1 } as const;

export interface AbsorbSpot {
  face: number;
  /** A hely közepe a lapon (m) és a térben. */
  u: number;
  v: number;
  at: [number, number, number];
  /** A korai visszavert hang ekkora része jön innen (0–1). */
  share: number;
}

const treatable = (f: RayFace) => f.kind !== "opening" && f.kind !== "treated";

/** Foltonként az energia a választott tartományban. */
export function heatOf(scene: RayScene, run: RayRun, range: HeatRange): Float32Array {
  const out = new Float32Array(scene.patches);
  for (const f of scene.faces) {
    if (!treatable(f)) continue;
    for (let p = f.patch0; p < f.patch0 + f.pu * f.pv; p++) for (const b of HEAT_RANGES[range]) out[p]! += run.map[p * B + b]!;
  }
  return out;
}

/** A legerősebb helyek csökkenő sorrendben, egymást nem fedve. */
export function absorbSpots(scene: RayScene, heat: Float32Array, count = 5): AbsorbSpot[] {
  const left = Float32Array.from(heat);
  const total = heat.reduce((s, v) => s + v, 0);
  if (!(total > 0)) return [];
  const out: AbsorbSpot[] = [];
  while (out.length < count) {
    let best: { face: number; i: number; j: number; sum: number; ni: number; nj: number } | null = null;
    scene.faces.forEach((f, face) => {
      if (!treatable(f)) return;
      const ni = Math.min(f.pu, Math.max(1, Math.round((SPOT.width * f.pu) / f.U)));
      const nj = Math.min(f.pv, Math.max(1, Math.round((SPOT.height * f.pv) / f.V)));
      for (let j = 0; j + nj <= f.pv; j++) {
        for (let i = 0; i + ni <= f.pu; i++) {
          let sum = 0;
          for (let b = 0; b < nj; b++) for (let a = 0; a < ni; a++) sum += left[f.patch0 + (j + b) * f.pu + i + a]!;
          if (!best || sum > best.sum) best = { face, i, j, sum, ni, nj };
        }
      }
    });
    const b = best as { face: number; i: number; j: number; sum: number; ni: number; nj: number } | null;
    if (!b || b.sum < total * 0.03) break;
    const f = scene.faces[b.face]!;
    for (let y = 0; y < b.nj; y++) for (let x = 0; x < b.ni; x++) left[f.patch0 + (b.j + y) * f.pu + b.i + x] = 0;
    const u = ((b.i + b.ni / 2) * f.U) / f.pu;
    const v = ((b.j + b.nj / 2) * f.V) / f.pv;
    out.push({ face: b.face, u, v, at: [0, 1, 2].map((k) => f.o[k]! + f.u[k]! * u + f.v[k]! * v) as [number, number, number], share: b.sum / total });
  }
  return out;
}

/**
 * Anyagok, amelyeket egy helyre tenni lehet. Az elnyelés közölt, szórt hangtérben mért táblából való (125–4000 Hz,
 * pyroomacoustics, MIT licenc); a valódi termék ettől eltérhet.
 */
export const ABSORBERS = {
  wool50: { alpha: [0.23, 0.59, 0.86, 0.86, 0.86, 0.86], cm: 5, gap: 0, kg: 40, on: "any" },
  fibre20gap50: { alpha: [0.2, 0.56, 0.82, 0.87, 0.7, 0.53], cm: 2, gap: 5, kg: null, on: "any" },
  foam: { alpha: [0.12, 0.33, 0.83, 0.97, 0.98, 0.95], cm: null, gap: 0, kg: null, on: "any" },
  curtain: { alpha: [0.06, 0.1, 0.38, 0.63, 0.7, 0.73], cm: null, gap: 9, kg: null, on: "wall" },
  carpet: { alpha: [0.08, 0.24, 0.57, 0.69, 0.71, 0.73], cm: null, gap: 0, kg: null, on: "floor" },
} as const;
export type AbsorberKey = keyof typeof ABSORBERS;

/**
 * Saját panel: az áramlási ellenállás (Pa·s/m²) a sűrűségből (kg/m³) becsülve, közölt mérésekre illesztett képlettel;
 * 40 kg/m³-es kőzetgyapotnál kb. 13 000. Forrás: Forum Acusticum 2023 (000635), MDPI Acoustics 7(4):62, Yang és mások
 * 2019 (poliészter), MDPI Materials 10(11):1277 (gyapjú), MDPI Sustainability 12(20):8477 (kender). Az üveggyapot
 * ellenállása a szál vastagságától erősen függ, ezért ott a becslés bizonytalanabb.
 */
export const POROUS = {
  rockwool: { kg: [30, 160], start: 50, sigma: (kg: number) => 46.7 * kg ** 1.53 },
  glasswool: { kg: [15, 60], start: 30, sigma: (kg: number) => 66.6 * kg ** 1.53 },
  polyester: { kg: [15, 50], start: 30, sigma: (kg: number) => 46.3 * kg ** 1.585 },
  sheepwool: { kg: [25, 40], start: 30, sigma: () => 7600 },
  hemp: { kg: [40, 90], start: 60, sigma: (kg: number) => 0.656 * kg ** 2.2 },
  foam: { kg: [9, 11], start: 10, sigma: () => 14000 },
} as const;
export type PorousKey = keyof typeof POROUS;
export const PANEL_CM = [1, 20] as const;
export const GAP_CM = [0, 30] as const;

export interface OwnPanel {
  material: PorousKey;
  kg: number;
  cm: number;
  gapCm: number;
}

/** A saját panel elnyelése a nyolc sávban, minden irányból érkező hangra. Számítás, nem mérés. */
export const ownPanelAlpha = (p: OwnPanel): number[] =>
  RAY_BANDS.map((f) => diffuseAbsorption({ flowResistivity: POROUS[p.material].sigma(p.kg), thickness: p.cm / 100, airGap: p.gapCm / 100 }, f));

const change = (scene: RayScene, spot: AbsorbSpot, alpha: readonly number[]) => {
  const surface = scene.faces[spot.face]!.surface;
  return alpha.map((a, b) => Math.min(0, 10 * Math.log10(Math.max(0.01, 1 - a) / Math.max(0.01, 1 - scene.alpha[surface * B + b]!))));
};
const mean = (bands: readonly number[], range: HeatRange) => {
  const r = HEAT_RANGES[range].filter((b) => b < bands.length);
  return r.reduce((s, b) => s + bands[b]!, 0) / r.length;
};
/** Ennyit változna a helyről visszavert hang (dB) a választott tartományban. */
export const effectOf = (scene: RayScene, spot: AbsorbSpot, alpha: readonly number[], range: HeatRange): number => mean(change(scene, spot, alpha), range);

/** Panel a helyre, a számításhoz: a lap elé kerül, a hely méretében. */
export function treat(scene: RayScene, spot: AbsorbSpot, alpha: readonly number[]): Treatment {
  const f = scene.faces[spot.face]!;
  const U = Math.min(SPOT.width, f.U);
  const V = Math.min(SPOT.height, f.V);
  const o = [0, 1, 2].map((k) => spot.at[k]! - (f.u[k]! * U) / 2 - (f.v[k]! * V) / 2 + f.n[k]! * 3e-3) as [number, number, number];
  return { wall: f.wall, o, u: f.u, v: f.v, n: f.n, U, V, alpha };
}

export interface AbsorberEffect {
  key: AbsorberKey;
  /** Ennyivel gyengébb a helyről visszavert hang sávonként (dB, negatív). */
  bands: number[];
  /** A választott tartomány átlaga (dB). */
  range: number;
}

/** Mit érnének az anyagok az adott helyen, a mostani felülethez képest; a leghatásosabb elöl. */
export function absorberEffects(scene: RayScene, spot: AbsorbSpot, range: HeatRange): AbsorberEffect[] {
  const f = scene.faces[spot.face]!;
  return (Object.keys(ABSORBERS) as AbsorberKey[])
    .filter((k) => {
      const on = ABSORBERS[k].on;
      return f.kind === "floor" ? on === "floor" : on === "any" || (on === "wall" && f.kind === "wall");
    })
    .map((key) => {
      const bands = change(scene, spot, ABSORBERS[key].alpha);
      return { key, bands, range: mean(bands, range) };
    })
    .sort((a, b) => a.range - b.range);
}
