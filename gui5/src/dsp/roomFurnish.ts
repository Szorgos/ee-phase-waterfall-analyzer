/**
 * Szobarajz: anyagok és bútorok, és a belőlük becsült lecsengés sávonként (Sabine: T = 0,161·V / A).
 *
 * A felületek értékei (véletlen beesésű elnyelési fok) közölt mérési táblából valók (pyroomacoustics, MIT licenc). A
 * tárgyaknál a „mért” jelű érték laborjegyzőkönyvből vagy cikkből, a „becslés” jelű a mért fotelből és székekből
 * levezetett érték. 125 Hz alatt nincs használható tábla, ezért a mélyhang-számítás nem innen veszi a lecsengést.
 */
import { ceilingOf, insidePlan, planOutline, shapeArea, shapeBounds, wallPoints, type RoomShape } from "@/dsp/roomShape";

export const DECAY_BANDS = [125, 250, 500, 1000, 2000, 4000] as const;
type Bands = readonly [number, number, number, number, number, number];

export const WALL_MATERIALS = ["plaster", "concrete", "drywall", "wood", "brick", "tile"] as const;
export const FLOOR_MATERIALS = ["laminate", "planks", "tile", "carpetThin", "carpetThick"] as const;
export const CEILING_MATERIALS = ["plaster", "drywall", "wood", "concrete"] as const;
export type RoomMaterial =
  | (typeof WALL_MATERIALS)[number]
  | (typeof FLOOR_MATERIALS)[number]
  | (typeof CEILING_MATERIALS)[number];

export const MATERIAL_ALPHA: Readonly<Record<RoomMaterial, Bands>> = {
  plaster: [0.01, 0.02, 0.02, 0.03, 0.03, 0.04],
  concrete: [0.01, 0.01, 0.02, 0.02, 0.02, 0.05],
  drywall: [0.15, 0.1, 0.06, 0.04, 0.04, 0.05],
  wood: [0.27, 0.23, 0.22, 0.15, 0.1, 0.07],
  brick: [0.08, 0.09, 0.12, 0.16, 0.22, 0.24],
  tile: [0.01, 0.01, 0.01, 0.02, 0.02, 0.02],
  laminate: [0.02, 0.03, 0.03, 0.03, 0.03, 0.02],
  planks: [0.18, 0.12, 0.1, 0.09, 0.08, 0.07],
  carpetThin: [0.02, 0.04, 0.08, 0.2, 0.35, 0.4],
  carpetThick: [0.08, 0.08, 0.3, 0.6, 0.75, 0.8],
};

export const FURNITURE_KINDS = [
  "sofa",
  "armchair",
  "chair",
  "bed",
  "rug",
  "shelf",
  "wardrobe",
  "table",
  "curtain",
  "lamp",
] as const;
export type FurnitureKind = (typeof FURNITURE_KINDS)[number];

export interface FurnitureSpec {
  /** Alapméret: szélesség, mélység, magasság (m). */
  size: readonly [number, number, number];
  /** Elnyelési felület darabonként (m²), vagy négyzetméterenként (`per: "area"`: szélesség × mélység vagy magasság). */
  absorb: Bands;
  per: "piece" | "floor" | "front";
  /** A szélesség állítható (szőnyeg, függöny, polc, szekrény); a tartomány méterben. */
  width?: readonly [number, number];
  source: "measured" | "estimate";
}

export const FURNITURE: Readonly<Record<FurnitureKind, FurnitureSpec>> = {
  sofa: { size: [2, 0.95, 0.85], absorb: [1.9, 2.1, 3.4, 4.1, 4.3, 4.3], per: "piece", source: "estimate" },
  armchair: { size: [0.95, 0.9, 0.9], absorb: [0.95, 1.05, 1.8, 2.2, 2.3, 2.3], per: "piece", source: "measured" },
  chair: { size: [0.45, 0.5, 0.85], absorb: [0.04, 0.02, 0.02, 0.03, 0.04, 0.02], per: "piece", source: "measured" },
  bed: { size: [1.7, 2.1, 0.75], absorb: [1.5, 2.2, 3, 3.4, 3.6, 3.6], per: "piece", source: "estimate" },
  rug: { size: [2.4, 1.7, 0.02], absorb: [0.08, 0.08, 0.3, 0.6, 0.75, 0.8], per: "floor", width: [0.8, 5], source: "measured" },
  shelf: { size: [1, 0.3, 1.9], absorb: [0.15, 0.15, 0.2, 0.25, 0.25, 0.25], per: "front", width: [0.4, 4], source: "estimate" },
  wardrobe: { size: [1.6, 0.6, 2], absorb: [0.12, 0.09, 0.06, 0.05, 0.05, 0.05], per: "front", width: [0.6, 4], source: "estimate" },
  table: { size: [1.2, 0.7, 0.42], absorb: [0.04, 0.03, 0.03, 0.03, 0.03, 0.03], per: "piece", source: "estimate" },
  curtain: { size: [1.6, 0.12, 2.3], absorb: [0.3, 0.45, 0.65, 0.56, 0.59, 0.71], per: "front", width: [0.5, 6], source: "measured" },
  lamp: { size: [0.4, 0.4, 1.5], absorb: [0, 0.01, 0.02, 0.03, 0.03, 0.03], per: "piece", source: "estimate" },
};

/** Egy letett bútor: a közepe az alaprajzon (m), az elfordulása (fok) és a szélessége, ha állítható. */
export interface PlacedFurniture {
  kind: FurnitureKind;
  x: number;
  y: number;
  turn: number;
  width?: number;
}

export function furnitureSize(f: PlacedFurniture): [number, number, number] {
  const { size, width } = FURNITURE[f.kind];
  const w = width && f.width !== undefined ? Math.min(Math.max(f.width, width[0]), width[1]) : size[0];
  return [w, size[1], size[2]];
}

/** Egy bútor elnyelési felülete sávonként (m²). */
export function furnitureAbsorption(f: PlacedFurniture): Bands {
  const s = FURNITURE[f.kind];
  const [w, d, h] = furnitureSize(f);
  const area = s.per === "piece" ? 1 : s.per === "floor" ? w * d : w * h;
  return s.absorb.map((a) => a * area) as unknown as Bands;
}

export interface RoomSurfaces {
  /** Falanként az anyag; a hiányzó fal az alapanyagot kapja. */
  walls: readonly (RoomMaterial | undefined)[];
  wall: RoomMaterial;
  floor: RoomMaterial;
  ceiling: RoomMaterial;
}

export interface ShapeMeasures {
  volume: number;
  floor: number;
  ceiling: number;
  /** Falanként a függőleges felület (m²), a ferde mennyezet alatti alacsonyabb résszel. */
  walls: number[];
}

/** A szoba térfogata és felületei, a ferde mennyezettel együtt. */
export function measureShape(shape: RoomShape, step = 0.05): ShapeMeasures {
  const h = ceilingOf(shape);
  const c = planOutline(shape);
  const b = shapeBounds(c);
  const nx = Math.max(1, Math.round((b.x1 - b.x0) / step));
  const ny = Math.max(1, Math.round((b.y1 - b.y0) / step));
  const dx = (b.x1 - b.x0) / nx;
  const dy = (b.y1 - b.y0) / ny;
  let cells = 0;
  let volume = 0;
  let ceiling = 0;
  for (let j = 0; j < ny; j++) {
    for (let i = 0; i < nx; i++) {
      const x = b.x0 + (i + 0.5) * dx;
      const y = b.y0 + (j + 0.5) * dy;
      if (!insidePlan(c, x, y)) continue;
      const z = h(x, y);
      cells++;
      volume += z;
      // A ferde rész felülete nagyobb, mint az alaprajzi vetülete
      ceiling += Math.hypot(1, (h(x + 1e-3, y) - z) / 1e-3, (h(x, y + 1e-3) - z) / 1e-3);
    }
  }
  const floor = shapeArea(shape);
  const scale = cells > 0 ? floor / cells : 0;
  const strip = (p: { x: number; y: number }, q: { x: number; y: number }) => {
    const len = Math.hypot(q.x - p.x, q.y - p.y);
    const n = Math.max(1, Math.round(len / step));
    let s = 0;
    for (let k = 0; k < n; k++) {
      const t = (k + 0.5) / n;
      s += h(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t);
    }
    return (s / n) * len;
  };
  const walls = shape.corners.map((_, i) => {
    const pts = wallPoints(shape, i);
    return pts.slice(1).reduce((s, q, k) => s + strip(pts[k]!, q), 0);
  });
  return { volume: volume * scale, floor, ceiling: ceiling * scale, walls };
}

/** Rések, ajtók, szerelvények: üres, valódi szobákban ennyivel több az elnyelés, mint a sima felületekből (m²). */
const LEAKAGE = 1;

export interface DecayEstimate {
  bands: typeof DECAY_BANDS;
  /** Utózengési idő (s) üresen és a bútorokkal. */
  empty: number[];
  furnished: number[];
}

export function estimateDecay(shape: RoomShape, surfaces: RoomSurfaces, furniture: readonly PlacedFurniture[]): DecayEstimate {
  const m = measureShape(shape);
  const things = furniture.map(furnitureAbsorption);
  const empty: number[] = [];
  const furnished: number[] = [];
  DECAY_BANDS.forEach((_, i) => {
    const a0 =
      LEAKAGE +
      m.floor * MATERIAL_ALPHA[surfaces.floor][i]! +
      m.ceiling * MATERIAL_ALPHA[surfaces.ceiling][i]! +
      m.walls.reduce((s, area, w) => s + area * MATERIAL_ALPHA[surfaces.walls[w] ?? surfaces.wall][i]!, 0);
    empty.push((0.161 * m.volume) / a0);
    furnished.push((0.161 * m.volume) / (a0 + things.reduce((s, t) => s + t[i]!, 0)));
  });
  return { bands: DECAY_BANDS, empty, furnished };
}
