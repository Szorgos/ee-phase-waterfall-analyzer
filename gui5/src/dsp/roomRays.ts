/**
 * Szobarajz: a közepes és a magas hangok útja tetszőleges alakú szobában, sugárkövetéssel (kb. 300 Hz fölött érvényes).
 *
 * A sugarak a hallgatótól indulnak visszafelé (a hang útja megfordítható), és a hangfalak helyén egy kis gömb méri, mennyi
 * energia éri el őket. Így közvetlenül adódik, melyik falfelületről érkezik a hallgatóhoz a hang. A felületek sávonként
 * nyelnek el, a szórt hányad véletlen irányba megy (Lambert), a többi tükröződik; a levegő elnyelése az ISO 9613-1 szerint.
 *
 * A mély hangok hullámként viselkednek, azokat a `roomWave.ts` számolja. Fázis és kioltás itt nincs. Helyet nem keres.
 */
import { FURNITURE, furnitureAbsorption, furnitureBase, furnitureParts, furnitureSize, MATERIAL_ALPHA, type PlacedFurniture, type RoomSurfaces } from "@/dsp/roomFurnish";
import type { RoomPlace, RoomPoint } from "@/dsp/roomModes";
import { DEFAULT_CELSIUS, speedOfSound } from "@/dsp/roomTemperature";
import { planOutline, shapeBounds, wallPoints, type RoomShape } from "@/dsp/roomShape";

export const RAY_BANDS = [125, 250, 500, 1000, 2000, 4000, 8000, 16000] as const;
const B = RAY_BANDS.length;

/** A mérőgömb sugara a hangfal helyén (m). */
export const SOURCE_RADIUS = 0.25;
/** A hisztogram felbontása (s) és hossza. */
export const RAY_BIN = 0.002;
export const RAY_BINS = 1024;
/** Eddig számít korainak a visszavert hang a közvetlen után (s): ez keveredik össze a legjobban a közvetlen hanggal. */
export const EARLY_SEC = 0.02;
/** Egy folt mérete a felületeken (m). */
export const PATCH = 0.25;

/** Ekkora távolságon belül számít egy pont a bútorhoz tartozónak (m). */
const CLEAR = 0.05;

/** Sík falaknál ennyi verődik vissza rendezetlenül; a bútoroknál több. */
const WALL_SCATTER = 0.1;
const THING_SCATTER = 0.6;

/** Elnyelés az átjárónál (a hang kimegy) és az ablaküvegnél (kétrétegű üvegezés, mért tábla). */
const PASSAGE = [1, 1, 1, 1, 1, 1];
const GLASS = [0.1, 0.07, 0.05, 0.03, 0.02, 0.02];

export type FaceKind = "treated" | "opening" | "wall" | "floor" | "ceiling" | "slope" | "cheek";

/** Egy sík lap: `o + a·u + b·v`, 0 ≤ a ≤ U, 0 ≤ b ≤ V; a normálisa a szobába néz. */
export interface RayFace {
  kind: FaceKind;
  /** Falnál, ferde síknál és oldallapnál a fal sorszáma, különben −1. */
  wall: number;
  o: [number, number, number];
  u: [number, number, number];
  v: [number, number, number];
  n: [number, number, number];
  U: number;
  V: number;
  /** Ferde rész oldallapja: csak a ferde sík fölötti része fal (b > a · rise). */
  rise: number;
  surface: number;
  /** A lap foltjai: az első sorszáma, és hány van a két irányban. */
  patch0: number;
  pu: number;
  pv: number;
}

export interface RayBox {
  x: number;
  y: number;
  z: number;
  /** Fél méretek a bútor saját irányaiban. */
  hx: number;
  hy: number;
  hz: number;
  cos: number;
  sin: number;
  surface: number;
}

export interface RayScene {
  faces: RayFace[];
  boxes: RayBox[];
  /** Felületenként nyolc sáv elnyelési foka. */
  alpha: Float32Array;
  scatter: Float32Array;
  patches: number;
  /** A levegő elnyelése sávonként (1/m, energiára). */
  air: Float32Array;
  /** A hang sebessége a szoba hőmérsékletén (m/s). */
  speed: number;
  listener: RoomPoint;
  sources: [RoomPoint, RoomPoint];
}

/** A levegő elnyelése (1/m, energiára) 20 °C-on, 50 % páratartalomnál, az ISO 9613-1 képletével. */
export function airAbsorption(f: number, celsius = DEFAULT_CELSIUS, humidity = 50): number {
  const T = celsius + 273.15;
  const T0 = 293.15;
  const psat = 10 ** (-6.8346 * (273.16 / T) ** 1.261 + 4.6151);
  const h = humidity * psat;
  const frO = 24 + (4.04e4 * h * (0.02 + h)) / (0.391 + h);
  const frN = (T / T0) ** -0.5 * (9 + 280 * h * Math.exp(-4.17 * ((T / T0) ** (-1 / 3) - 1)));
  const db =
    8.686 *
    f *
    f *
    (1.84e-11 * (T / T0) ** 0.5 +
      (T / T0) ** -2.5 * ((0.01275 * Math.exp(-2239.1 / T)) / (frO + (f * f) / frO) + (0.1068 * Math.exp(-3352 / T)) / (frN + (f * f) / frN)));
  return (db * Math.LN10) / 10;
}

/** Hat sáv kiegészítése nyolcra: a táblák 4 kHz-ig tartanak, fölötte az utolsó érték áll. */
const eight = (a: ArrayLike<number>) => RAY_BANDS.map((_, i) => Math.min(1, Math.max(0.001, a[Math.min(i, a.length - 1)]!)));

/** A próbapanel kinézete a 3D rajzon; a számítást nem érinti. */
export interface PanelLook {
  kind: "fabric" | "foam" | "curtain" | "rug";
  cm: number;
  gapCm: number;
}

/** Próbaképpen feltett panel egy lap előtt. */
export interface Treatment {
  look?: PanelLook;
  wall: number;
  o: [number, number, number];
  u: [number, number, number];
  v: [number, number, number];
  n: [number, number, number];
  U: number;
  V: number;
  alpha: readonly number[];
}

export interface RayLayout extends Record<RoomPlace, RoomPoint> {
  treatments?: readonly Treatment[];
  /** A szoba hőmérséklete (°C); nélküle 20. */
  celsius?: number;
  shape: RoomShape;
  surfaces: RoomSurfaces;
  furniture: readonly PlacedFurniture[];
}

export function buildRayScene(layout: RayLayout): RayScene {
  const { shape, surfaces } = layout;
  const H = shape.height;
  const c = shape.corners;
  const n = c.length;
  const line = planOutline(shape);
  const b = shapeBounds(line);
  let area = 0;
  for (let i = 0; i < line.length; i++) {
    const p = line[i]!;
    const q = line[(i + 1) % line.length]!;
    area += p.x * q.y - q.x * p.y;
  }
  const turn = Math.sign(area) || 1;
  const alphas: number[][] = [];
  const scatter: number[] = [];
  const surface = (a: ArrayLike<number>, s: number) => {
    alphas.push(eight(a));
    scatter.push(s);
    return alphas.length - 1;
  };
  const faces: RayFace[] = [];
  let patches = 0;
  const face = (kind: FaceKind, wall: number, o: number[], u: number[], v: number[], nn: number[], U: number, V: number, s: number, rise = 0) => {
    const pu = Math.max(1, Math.ceil(U / PATCH));
    const pv = Math.max(1, Math.ceil(V / PATCH));
    faces.push({ kind, wall, o: o as RayFace["o"], u: u as RayFace["u"], v: v as RayFace["v"], n: nn as RayFace["n"], U, V, rise, surface: s, patch0: patches, pu, pv });
    patches += pu * pv;
  };

  for (let i = 0; i < n; i++) {
    const s = surface(MATERIAL_ALPHA[surfaces.walls[i] ?? surfaces.wall], WALL_SCATTER);
    const pts = wallPoints(shape, i);
    for (let k = 0; k < pts.length - 1; k++) {
      const p = pts[k]!;
      const q = pts[k + 1]!;
      const len = Math.hypot(q.x - p.x, q.y - p.y);
      const ux = (q.x - p.x) / len;
      const uy = (q.y - p.y) / len;
      face("wall", i, [p.x, p.y, 0], [ux, uy, 0], [0, 0, 1], [-uy * turn, ux * turn, 0], len, H, s);
    }
  }
  // A nyílás lapja egy hajszállal a fal előtt áll, így a sugár azt éri el előbb
  for (const o of shape.openings ?? []) {
    const p = c[o.wall]!;
    const q = c[(o.wall + 1) % n]!;
    const len = Math.hypot(q.x - p.x, q.y - p.y);
    const ux = (q.x - p.x) / len;
    const uy = (q.y - p.y) / len;
    const [nx, ny] = [-uy * turn, ux * turn];
    face("opening", o.wall, [p.x + ux * o.start + nx * 2e-3, p.y + uy * o.start + ny * 2e-3, o.sill], [ux, uy, 0], [0, 0, 1], [nx, ny, 0], o.width, o.height, surface(o.window ? GLASS : PASSAGE, 0));
  }
  const W = b.x1 - b.x0;
  const D = b.y1 - b.y0;
  face("floor", -1, [b.x0, b.y0, 0], [1, 0, 0], [0, 1, 0], [0, 0, 1], W, D, surface(MATERIAL_ALPHA[surfaces.floor], WALL_SCATTER));
  const top = surface(MATERIAL_ALPHA[surfaces.ceiling], WALL_SCATTER);
  face("ceiling", -1, [b.x0, b.y0, H], [1, 0, 0], [0, 1, 0], [0, 0, -1], W, D, top);

  for (const q of layout.treatments ?? []) face("treated", q.wall, q.o, q.u, q.v, q.n, q.U, q.V, surface(q.alpha, WALL_SCATTER));

  // A ferde síkok kiterjedése ugyanaz, mint a `ceilingOf` függvényben
  const convex = (i: number): boolean => {
    const p = c[(i + n - 1) % n]!;
    const q = c[i % n]!;
    const r = c[(i + 1) % n]!;
    return ((q.x - p.x) * (r.y - q.y) - (q.y - p.y) * (r.x - q.x)) * turn > 0;
  };
  for (const s of shape.slopes) {
    const p = c[s.wall]!;
    const q = c[(s.wall + 1) % n]!;
    const len = Math.hypot(q.x - p.x, q.y - p.y);
    const ux = (q.x - p.x) / len;
    const uy = (q.y - p.y) / len;
    const nx = -uy * turn;
    const ny = ux * turn;
    const from = convex(s.wall) ? -s.width : 0;
    const to = len + (convex(s.wall + 1) ? s.width : 0);
    const up = H - s.low;
    const slant = Math.hypot(s.width, up);
    const at = (along: number, off: number, z: number) => [p.x + ux * along + nx * off, p.y + uy * along + ny * off, z];
    face("slope", s.wall, at(from, 0, s.low), [ux, uy, 0], [(nx * s.width) / slant, (ny * s.width) / slant, up / slant], [(nx * up) / slant, (ny * up) / slant, -s.width / slant], to - from, slant, top);
    if (shape.arcs?.some((o) => o.wall === s.wall && o.out)) {
      face("slope", s.wall, at(from, -len / 2, s.low), [ux, uy, 0], [nx, ny, 0], [0, 0, -1], to - from, len / 2, top);
    }
    // Beugró saroknál a ferde rész a fal végén véget ér: ott függőleges oldallap zárja le
    for (const [along, dir] of [
      [from, convex(s.wall) ? 0 : -1],
      [to, convex(s.wall + 1) ? 0 : 1],
    ] as const) {
      if (dir !== 0) face("cheek", s.wall, at(along, 0, s.low), [nx, ny, 0], [0, 0, 1], [ux * dir, uy * dir, 0], s.width, up, top, up / s.width);
    }
  }

  const boxes = layout.furniture.flatMap((f): RayBox[] => {
    const h = furnitureSize(f)[2];
    const parts = furnitureParts(f);
    const base = furnitureBase(f);
    // A bútor elnyelési felülete a szabadon álló felületére elosztva
    const s = FURNITURE[f.kind];
    const free = parts.reduce((a, q) => a + (s.per === "floor" && f.kind === "rug" ? q.w * q.d : s.wall !== undefined ? q.w * h : q.w * q.d + 2 * h * (q.w + q.d)), 0);
    const id = surface(furnitureAbsorption(f).map((v) => v / free), THING_SCATTER);
    const t = (f.turn * Math.PI) / 180;
    const [cos, sin] = [Math.cos(t), Math.sin(t)];
    return parts.flatMap((q): RayBox[] => {
      const [x, y] = [f.x + q.x * cos - q.y * sin, f.y + q.x * sin + q.y * cos];
      // Aki a bútoron ül, annak a feje, és a bútoron álló hangfal is a bútor fölött van: a doboz alattuk véget ér
      let top = base + h;
      for (const s of [layout.listener, layout.left, layout.right]) {
        const [rx, ry] = [s.x - x, s.y - y];
        const inside = Math.abs(rx * cos + ry * sin) < q.w / 2 + CLEAR && Math.abs(-rx * sin + ry * cos) < q.d / 2 + CLEAR;
        if (inside && s.z > base - CLEAR) top = Math.min(top, s.z - SOURCE_RADIUS);
      }
      const hz = (top - base) / 2;
      return hz < 0.005 ? [] : [{ x, y, z: base + hz, hx: q.w / 2, hy: q.d / 2, hz, cos, sin, surface: id }];
    });
  });
  return {
    faces,
    boxes,
    alpha: Float32Array.from(alphas.flat()),
    scatter: Float32Array.from(scatter),
    patches,
    air: Float32Array.from(RAY_BANDS, (f) => airAbsorption(f, layout.celsius ?? DEFAULT_CELSIUS)),
    speed: speedOfSound(layout.celsius ?? DEFAULT_CELSIUS),
    listener: layout.listener,
    sources: [layout.left, layout.right],
  };
}

export interface RayRun {
  /** Energia időbeli eloszlása: `idő · 8 + sáv`; 1 hangfal 1 m-ről közvetlenül: 1 / 4π. */
  hist: Float32Array;
  /** Foltonként a korai visszavert energia: `folt · 8 + sáv`. */
  map: Float32Array;
  rays: number;
  /** Ennyi sugár tévedt ki a szobából (kerekítés); nem számít bele semmibe. */
  lost: number;
}

/** Ugyanaz a véletlen sorozat processzoron és videokártyán (PCG). */
export function rayRandom(ray: number, bounce: number, k: number): number {
  let s = (Math.imul(ray, 747796405) + Math.imul(bounce, 2891336453) + Math.imul(k, 277803737) + 2891336453) >>> 0;
  s = Math.imul((s >>> ((s >>> 28) + 4)) ^ s, 277803737) >>> 0;
  s = ((s >>> 22) ^ s) >>> 0;
  s = (Math.imul(s, 747796405) + 2891336453) >>> 0;
  s = Math.imul((s >>> ((s >>> 28) + 4)) ^ s, 277803737) >>> 0;
  s = ((s >>> 22) ^ s) >>> 0;
  return (s >>> 8) / 16777216;
}

/** Az i. sugár iránya: egyenletes gömbi eloszlás. */
export function rayDirection(i: number, n: number): [number, number, number] {
  const z = 1 - (2 * i + 1) / n;
  const r = Math.sqrt(Math.max(0, 1 - z * z));
  const a = ((i * 0.6180339887498949) % 1) * 2 * Math.PI;
  return [r * Math.cos(a), r * Math.sin(a), z];
}

export const MAX_BOUNCES = 160;
const EPS = 1e-4;
/** Ennél kisebb maradék energiánál a sugár véget ér (−70 dB). */
const FADED = 1e-7;

/** A sugárkövetés processzoron. Részletekben fut, hogy a felület közben ne akadjon. */
export async function traceRaysCpu(scene: RayScene, rays: number, stop: () => boolean = () => false): Promise<RayRun> {
  const { faces, boxes, alpha, scatter, air, sources, listener, speed } = scene;
  const hist = new Float32Array(RAY_BINS * B);
  const map = new Float32Array(scene.patches * B);
  const direct = sources.map((s) => Math.hypot(s.x - listener.x, s.y - listener.y, s.z - listener.z));
  const volume = (4 / 3) * Math.PI * SOURCE_RADIUS ** 3;
  const reach = RAY_BIN * RAY_BINS * speed;
  const e = new Float64Array(B);
  let lost = 0;
  let tick = performance.now();
  for (let ray = 0; ray < rays; ray++) {
    if ((ray & 255) === 0 && performance.now() - tick > 12) {
      await new Promise((r) => setTimeout(r, 0));
      if (stop()) throw new Error("rays_stopped");
      tick = performance.now();
    }
    let [dx, dy, dz] = rayDirection(ray, rays);
    let { x, y, z } = listener;
    let path = 0;
    let first = -1;
    e.fill(1 / (rays * volume));
    const faint = FADED / (rays * volume);
    for (let bounce = 0; bounce < MAX_BOUNCES; bounce++) {
      // A legközelebbi lap
      let t = Infinity;
      let surface = -1;
      let patch = -1;
      let nx = 0;
      let ny = 0;
      let nz = 0;
      for (const f of faces) {
        const facing = dx * f.n[0] + dy * f.n[1] + dz * f.n[2];
        if (facing > -1e-9) continue;
        const ox = f.o[0] - x;
        const oy = f.o[1] - y;
        const oz = f.o[2] - z;
        const s = (ox * f.n[0] + oy * f.n[1] + oz * f.n[2]) / facing;
        if (s < 0 || s >= t) continue;
        const px = dx * s - ox;
        const py = dy * s - oy;
        const pz = dz * s - oz;
        const a = px * f.u[0] + py * f.u[1] + pz * f.u[2];
        const q = px * f.v[0] + py * f.v[1] + pz * f.v[2];
        if (a < -EPS || a > f.U + EPS || q < -EPS || q > f.V + EPS || q < a * f.rise) continue;
        t = s;
        surface = f.surface;
        nx = f.n[0];
        ny = f.n[1];
        nz = f.n[2];
        patch =
          f.patch0 +
          Math.min(f.pu - 1, Math.max(0, Math.floor((a / f.U) * f.pu))) +
          f.pu * Math.min(f.pv - 1, Math.max(0, Math.floor((q / f.V) * f.pv)));
      }
      for (const o of boxes) {
        const rx = x - o.x;
        const ry = y - o.y;
        const lx = rx * o.cos + ry * o.sin;
        const ly = -rx * o.sin + ry * o.cos;
        const lz = z - o.z;
        const ax = dx * o.cos + dy * o.sin;
        const ay = -dx * o.sin + dy * o.cos;
        const ix = 1 / (Math.abs(ax) < 1e-9 ? 1e-9 : ax);
        const iy = 1 / (Math.abs(ay) < 1e-9 ? 1e-9 : ay);
        const iz = 1 / (Math.abs(dz) < 1e-9 ? 1e-9 : dz);
        const tx = -Math.abs(ix) * o.hx - lx * ix;
        const ty = -Math.abs(iy) * o.hy - ly * iy;
        const tz = -Math.abs(iz) * o.hz - lz * iz;
        const near = Math.max(tx, ty, tz);
        const far = Math.min(Math.abs(ix) * o.hx - lx * ix, Math.abs(iy) * o.hy - ly * iy, Math.abs(iz) * o.hz - lz * iz);
        if (near < 0 || near >= far || near >= t) continue;
        t = near;
        surface = o.surface;
        patch = -1;
        nx = ny = nz = 0;
        if (near === tz) nz = -Math.sign(dz);
        else if (near === tx) {
          nx = -Math.sign(ax) * o.cos;
          ny = -Math.sign(ax) * o.sin;
        } else {
          nx = Math.sign(ay) * o.sin;
          ny = -Math.sign(ay) * o.cos;
        }
      }
      if (surface < 0) {
        lost++;
        break;
      }
      for (let k = 0; k < 2; k++) {
        const s = sources[k]!;
        const sx = s.x - x;
        const sy = s.y - y;
        const sz = s.z - z;
        const mid = sx * dx + sy * dy + sz * dz;
        const h2 = SOURCE_RADIUS * SOURCE_RADIUS - (sx * sx + sy * sy + sz * sz - mid * mid);
        if (h2 <= 0) continue;
        const half = Math.sqrt(h2);
        const chord = Math.min(t, mid + half) - Math.max(0, mid - half);
        if (chord <= 0) continue;
        const d = path + mid;
        const bin = Math.floor(d / speed / RAY_BIN);
        const early = first >= 0 && d - direct[k]! <= EARLY_SEC * speed;
        for (let i = 0; i < B; i++) {
          const w = e[i]! * chord * Math.exp(-air[i]! * d);
          if (bin >= 0 && bin < RAY_BINS) hist[bin * B + i]! += w;
          if (early) map[first * B + i]! += w;
        }
      }
      path += t;
      if (bounce === 0) first = patch;
      let left = 0;
      for (let i = 0; i < B; i++) left = Math.max(left, (e[i]! *= 1 - alpha[surface * B + i]!));
      if (path > reach || left < faint) break;
      x += dx * t + nx * EPS;
      y += dy * t + ny * EPS;
      z += dz * t + nz * EPS;
      if (rayRandom(ray, bounce, 0) < scatter[surface]!) {
        // Szórt visszaverődés: egyenletes gömbi pont a normális végén
        const cz = 2 * rayRandom(ray, bounce, 1) - 1;
        const a = 2 * Math.PI * rayRandom(ray, bounce, 2);
        const r = Math.sqrt(Math.max(0, 1 - cz * cz));
        dx = nx + r * Math.cos(a);
        dy = ny + r * Math.sin(a);
        dz = nz + cz;
      } else {
        const p = 2 * (dx * nx + dy * ny + dz * nz);
        dx -= p * nx;
        dy -= p * ny;
        dz -= p * nz;
      }
      const l = Math.hypot(dx, dy, dz) || 1;
      dx /= l;
      dy /= l;
      dz /= l;
    }
  }
  return { hist, map, rays, lost };
}

export interface RayResult {
  /** Lecsengési idő sávonként (s), a −5 … −25 dB szakaszból; `null`, ha nem határozható meg. */
  decay: (number | null)[];
  /** A 80 ms-ig és az azután érkező energia aránya (dB) sávonként. */
  clarity: number[];
  /** A közvetlen hang energiája a két hangfaltól együtt, elnyelés nélkül. */
  direct: number;
  run: RayRun;
}

export function rayResult(scene: RayScene, run: RayRun): RayResult {
  const { listener: l, sources } = scene;
  const dist = sources.map((s) => Math.hypot(s.x - l.x, s.y - l.y, s.z - l.z));
  const start = Math.floor(Math.min(...dist) / scene.speed / RAY_BIN);
  const split = start + Math.round(0.08 / RAY_BIN);
  const decay: (number | null)[] = [];
  const clarity: number[] = [];
  for (let i = 0; i < B; i++) {
    const sum = new Float64Array(RAY_BINS + 1);
    for (let n = RAY_BINS - 1; n >= 0; n--) sum[n] = sum[n + 1]! + run.hist[n * B + i]!;
    const total = sum[0]!;
    clarity.push(total > 0 ? 10 * Math.log10(Math.max(1e-12, total - sum[split]!) / Math.max(1e-12, sum[split]!)) : 0);
    // Egyenes illesztése a visszafelé összegzett energiára
    let [m, st, sy, stt, sty] = [0, 0, 0, 0, 0];
    let last = 0;
    for (let n = start; n < RAY_BINS && total > 0; n++) {
      const v = 10 * Math.log10(sum[n]! / total);
      last = v;
      if (v > -5) continue;
      if (v < -25 || !Number.isFinite(v)) break;
      const t = n * RAY_BIN;
      m++;
      st += t;
      sy += v;
      stt += t * t;
      sty += t * v;
    }
    const slope = m > 4 ? (m * sty - st * sy) / (m * stt - st * st) : 0;
    decay.push(slope < 0 && last < -24 ? -60 / slope : null);
  }
  return { decay, clarity, direct: dist.reduce((s, d) => s + 1 / (4 * Math.PI * d * d), 0), run };
}

export type RayBackend = (scene: RayScene, rays: number, stop?: () => boolean) => Promise<RayRun>;
