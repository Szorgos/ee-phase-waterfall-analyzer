/**
 * Szobarajz: hol érkezik a hallgatóhoz a legtöbb korai visszavert hang, és mennyit venne el belőle egy adott anyag.
 *
 * A foltokat a `roomRays.ts` számolja a beállított helyekre. Itt csak összegezzük őket: a legerősebb foltok köré egy
 * panelnyi terület kerül. Elrendezést nem keres, bútort és hangfalat nem mozgat; a hatást a felhasználó által
 * választott helyre és anyagra számolja ki.
 */
import { diffuseAbsorption } from "@/dsp/porousAbsorber";
import { RAY_BANDS, type PanelLook, type RayFace, type RayRun, type RayScene, type Treatment } from "@/dsp/roomRays";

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

export const treatable = (f: RayFace) => f.kind !== "opening" && f.kind !== "treated";

/** Foltonként az energia a választott tartományban. A panelek lapjai is benne vannak: azok sem nyelnek el mindent. */
export function heatOf(scene: RayScene, run: RayRun, range: HeatRange): Float32Array {
  const out = new Float32Array(scene.patches);
  for (const f of scene.faces) {
    if (f.kind === "opening") continue;
    for (let p = f.patch0; p < f.patch0 + f.pu * f.pv; p++) for (const b of HEAT_RANGES[range]) out[p]! += run.map[p * B + b]!;
  }
  return out;
}

/** A panelekkel számolt térkép a panel nélküli szoba foltjaira írva: ugyanazok a lapok, más sorszámmal. */
export function onBase(base: RayScene, scene: RayScene, heat: Float32Array): Float32Array {
  const out = new Float32Array(base.patches);
  const from = scene.faces.filter(treatable);
  base.faces.filter(treatable).forEach((f, i) => {
    const g = from[i];
    if (g && g.pu === f.pu && g.pv === f.pv) out.set(heat.subarray(g.patch0, g.patch0 + g.pu * g.pv), f.patch0);
  });
  // A panelről visszaverődő hang ahhoz a falrészhez tartozik, amelyet eltakar
  for (const q of scene.faces) {
    if (q.kind !== "treated") continue;
    for (let j = 0; j < q.pv; j++) {
      for (let i = 0; i < q.pu; i++) {
        const p = [0, 1, 2].map((k) => q.o[k]! + (q.u[k]! * q.U * (i + 0.5)) / q.pu + (q.v[k]! * q.V * (j + 0.5)) / q.pv);
        const on = (f: RayFace, e: readonly number[]) => [0, 1, 2].reduce((s, k) => s + (p[k]! - f.o[k]!) * e[k]!, 0);
        const f = base.faces.find((g) => treatable(g) && Math.abs(on(g, g.n)) < 0.02 && on(g, g.u) >= 0 && on(g, g.u) < g.U && on(g, g.v) >= 0 && on(g, g.v) < g.V);
        if (f) out[f.patch0 + Math.floor((on(f, f.v) / f.V) * f.pv) * f.pu + Math.floor((on(f, f.u) / f.U) * f.pu)]! += heat[q.patch0 + j * q.pu + i]!;
      }
    }
  }
  return out;
}

/** A rajzhoz a szomszédos foltokkal elsimított energia (kb. fél méteres sugárban), a kezelhető lapok sorrendjében. */
export function softHeat(scene: RayScene, heat: Float32Array): Float32Array {
  const parts = scene.faces.filter(treatable).map((f) => {
    let cells = Float32Array.from(heat.subarray(f.patch0, f.patch0 + f.pu * f.pv));
    for (const [step, n, at] of [[1, f.pu, (i: number) => i % f.pu], [f.pu, f.pv, (i: number) => Math.floor(i / f.pu)]] as const) {
      for (let pass = 0; pass < 2; pass++) {
        const from = cells;
        cells = from.map((v, i) => (2 * v + (at(i) > 0 ? from[i - step]! : v) + (at(i) < n - 1 ? from[i + step]! : v)) / 4);
      }
    }
    return cells;
  });
  const out = new Float32Array(parts.reduce((s, p) => s + p.length, 0));
  let k = 0;
  for (const p of parts) out.set(p, (k += p.length) - p.length);
  return out;
}

/** Az elsimított foltok 0–1 erőssége: a legerősebb folttól 15 dB-ig látszik. */
export const glowLevels = (soft: Float32Array, top: number): Float32Array => soft.map((v) => Math.min(1, Math.max(0, 1 + (10 * Math.log10(Math.max(1e-12, v / top))) / 15)));

/** A helyről érkező korai hang aránya az eredeti összeshez képest. */
export function shareOf(scene: RayScene, spot: AbsorbSpot, heat: Float32Array, total: number): number {
  const f = scene.faces[spot.face]!;
  const cell = (at: number, size: number, n: number, side: number) => {
    const count = Math.min(n, Math.max(1, Math.round((side * n) / size)));
    return [Math.round((at * n) / size - count / 2), count] as const;
  };
  const [i, ni] = cell(spot.u, f.U, f.pu, SPOT.width);
  const [j, nj] = cell(spot.v, f.V, f.pv, SPOT.height);
  let sum = 0;
  for (let b = 0; b < nj; b++) for (let a = 0; a < ni; a++) sum += heat[f.patch0 + (j + b) * f.pu + i + a] ?? 0;
  return total > 0 ? sum / total : 0;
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
export const ABSORBER_LOOK: Record<AbsorberKey, PanelLook> = {
  wool50: { kind: "fabric", cm: 5, gapCm: 0 },
  fibre20gap50: { kind: "fabric", cm: 2, gapCm: 5 },
  foam: { kind: "foam", cm: 7, gapCm: 0 },
  curtain: { kind: "curtain", cm: 2, gapCm: 9 },
  carpet: { kind: "rug", cm: 2, gapCm: 0 },
};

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
export function treat(scene: RayScene, spot: AbsorbSpot, alpha: readonly number[], look?: PanelLook): Treatment {
  const f = scene.faces[spot.face]!;
  const U = Math.min(SPOT.width, f.U);
  const V = Math.min(SPOT.height, f.V);
  const o = [0, 1, 2].map((k) => spot.at[k]! - (f.u[k]! * U) / 2 - (f.v[k]! * V) / 2 + f.n[k]! * 3e-3) as [number, number, number];
  return { wall: f.wall, o, u: f.u, v: f.v, n: f.n, U, V, alpha, ...(look ? { look } : {}) };
}

/** A helyen már van-e panel: a hely közepe a panelre esik. */
export const covers = (t: Treatment, spot: AbsorbSpot): boolean => {
  const d = [0, 1, 2].map((k) => spot.at[k]! - t.o[k]!);
  const on = (e: readonly number[]) => d[0]! * e[0]! + d[1]! * e[1]! + d[2]! * e[2]!;
  return Math.abs(on(t.n)) < 0.05 && on(t.u) > 0 && on(t.u) < t.U && on(t.v) > 0 && on(t.v) < t.V;
};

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
