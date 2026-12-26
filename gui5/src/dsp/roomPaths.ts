/**
 * Szobarajz: a hang útja a hangfaltól a hallgatóig, a 3D rajzhoz. A közvetlen út, az egyszer és a kétszer visszaverődő
 * utak a tükörforrások módszerével, a falak és a bútorok takarásával; és ahová csak szórt hang jut, ott a folton
 * átmenő út. Nem rajzol olyat, ami a beállított szobában nem létezik.
 */
import type { AbsorbSpot } from "@/dsp/roomAbsorb";
import { RAY_BANDS, type RayFace, type RayScene, type Treatment } from "@/dsp/roomRays";
import type { RoomPoint } from "@/dsp/roomModes";

type V3 = [number, number, number];

export interface SoundPath {
  /** Hangfal, visszaverődések, hallgató (m; x, y a padlón, z a magasság). */
  points: V3[];
  /** A hangnyomás a közvetlen hanghoz képest (0–1). */
  level: number;
  /** Ennyire gyengítik a próbapanelek (hangnyomás, 0–1; 1: nincs panel az útjában), és hányadik pontnál. */
  weaken: number;
  weakenAt: number;
  /** Amelyik számozott helyről a hallgatóhoz ér; −1, ha egyikről sem. */
  spot: number;
  /** Szórt visszaverődés a hely közepén, nem tükröződés. */
  scattered: boolean;
}

export const MAX_PATHS = 40;
/** Ennél gyengébb út nem kerül a rajzra (−26 dB). */
const FAINT = 0.05;
/** Ekkora távolságon belül (m) számít egy pont a lapra esőnek. */
const TOUCH = 1e-3;

const at = (p: RoomPoint): V3 => [p.x, p.y, p.z];
const sub = (a: V3, b: V3): V3 => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const dot = (a: V3, b: V3) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const far = (a: V3, b: V3) => Math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
const height = (f: { o: V3; n: V3 }, p: V3) => dot(sub(p, f.o), f.n);

const within = (f: { o: V3; u: V3; v: V3; U: number; V: number; rise?: number }, p: V3): boolean => {
  const d = sub(p, f.o);
  const a = dot(d, f.u);
  const b = dot(d, f.v);
  return a > -TOUCH && a < f.U + TOUCH && b > -TOUCH && b < f.V + TOUCH && b >= a * (f.rise ?? 0);
};

/** Akadálytalan-e a két pont közti egyenes (a végpontok a lapokon lehetnek). */
export function clearBetween(scene: RayScene, a: V3, b: V3): boolean {
  const d = sub(b, a);
  const len = Math.hypot(...d);
  if (len < TOUCH) return true;
  for (const f of scene.faces) {
    if (f.kind === "opening" || f.kind === "treated") continue;
    const facing = dot(d, f.n);
    if (facing > -1e-9) continue;
    const s = -height(f, a) / facing;
    if (s * len < TOUCH || (1 - s) * len < TOUCH) continue;
    if (within(f, [a[0] + d[0] * s, a[1] + d[1] * s, a[2] + d[2] * s])) return false;
  }
  for (const o of scene.boxes) {
    const [rx, ry] = [a[0] - o.x, a[1] - o.y];
    const p = [rx * o.cos + ry * o.sin, -rx * o.sin + ry * o.cos, a[2] - o.z];
    const q = [d[0] * o.cos + d[1] * o.sin, -d[0] * o.sin + d[1] * o.cos, d[2]];
    let near = -Infinity;
    let end = Infinity;
    [o.hx, o.hy, o.hz].forEach((h, k) => {
      const v = Math.abs(q[k]!) < 1e-9 ? 1e-9 : q[k]!;
      const [s, e] = [(-h - p[k]!) / v, (h - p[k]!) / v];
      near = Math.max(near, Math.min(s, e));
      end = Math.min(end, Math.max(s, e));
    });
    if (near < end && near * len > TOUCH && (1 - near) * len > TOUCH) return false;
  }
  return true;
}

const mirror = (f: RayFace, p: V3): V3 => {
  const h = 2 * height(f, p);
  return [p[0] - h * f.n[0], p[1] - h * f.n[1], p[2] - h * f.n[2]];
};
/** Ahol a két pont közti egyenes átmegy a lapon; `null`, ha mellette megy el. */
const cross = (f: RayFace, from: V3, to: V3): V3 | null => {
  const [a, b] = [height(f, from), height(f, to)];
  if (a <= TOUCH || b >= -TOUCH) return null;
  const s = a / (a - b);
  const p: V3 = [from[0] + (to[0] - from[0]) * s, from[1] + (to[1] - from[1]) * s, from[2] + (to[2] - from[2]) * s];
  if (!within(f, p)) return null;
  // A lap szélére, két fal találkozásába eső pontot nem vesszük visszaverődésnek
  const [u, v] = [dot(sub(p, f.o), f.u), dot(sub(p, f.o), f.v)];
  return u > TOUCH && u < f.U - TOUCH && v > TOUCH && v < f.V - TOUCH ? p : null;
};

export function soundPaths(scene: RayScene, spots: readonly AbsorbSpot[], panels: readonly Treatment[], bands: readonly number[]): SoundPath[] {
  const B = RAY_BANDS.length;
  const mean = (alpha: (b: number) => number) => bands.reduce((s, b) => s + alpha(b), 0) / bands.length;
  const absorbed = scene.scatter.length ? Array.from(scene.scatter, (_, s) => mean((b) => scene.alpha[s * B + b]!)) : [];
  const walls = scene.faces.filter((f) => f.kind !== "opening" && f.kind !== "treated");
  const openings = scene.faces.filter((f) => f.kind === "opening");
  const L = at(scene.listener);

  /** Az út ereje és a panelek hatása a visszaverődési pontokból. */
  const finish = (S: V3, hits: { f: RayFace; p: V3 }[], scattered = false, spot = -1): SoundPath | null => {
    const points = [S, ...hits.map((h) => h.p), L];
    let energy = 1;
    let weaken = 1;
    let weakenAt = 0;
    hits.forEach(({ f, p }, i) => {
      const hole = openings.find((o) => Math.abs(height(o, p)) < 0.02 && within(o, p));
      const alpha = absorbed[(hole ?? f).surface]!;
      energy *= (1 - alpha) * (1 - scene.scatter[(hole ?? f).surface]!);
      const panel = panels.find((q) => Math.abs(height(q, p)) < 0.02 && dot(q.n, f.n) > 0.99 && within(q, p));
      if (panel) {
        weaken *= Math.sqrt(Math.min(1, Math.max(0, 1 - mean((b) => panel.alpha[Math.min(b, panel.alpha.length - 1)]!)) / Math.max(0.01, 1 - alpha)));
        weakenAt = i + 1;
      }
    });
    for (let i = 1; i < points.length; i++) if (!clearBetween(scene, points[i - 1]!, points[i]!)) return null;
    let length = 0;
    for (let i = 1; i < points.length; i++) length += far(points[i - 1]!, points[i]!);
    const last = hits.at(-1);
    const found = spot >= 0 || !last ? spot : spots.findIndex((s) => scene.faces[s.face] === last.f && Math.abs(dot(sub(last.p, s.at), last.f.u)) <= 0.5 && Math.abs(dot(sub(last.p, s.at), last.f.v)) <= 0.5);
    return { points, level: Math.min(1, (far(S, L) / Math.max(0.1, length)) * Math.sqrt(energy)), weaken, weakenAt, spot: found, scattered };
  };

  const direct: SoundPath[] = [];
  const marked: SoundPath[] = [];
  const other: SoundPath[] = [];
  const add = (p: SoundPath | null) => {
    if (p && p.level >= FAINT) (p.spot >= 0 ? marked : other).push(p);
  };
  for (const source of scene.sources) {
    const S = at(source);
    const straight = finish(S, []);
    if (straight) direct.push(straight);
    const front = walls.filter((f) => height(f, S) > TOUCH);
    const back = walls.filter((f) => height(f, L) > TOUCH);
    for (const f of front) {
      const p = cross(f, L, mirror(f, S));
      if (p) add(finish(S, [{ f, p }]));
    }
    for (const f of front) {
      const image = mirror(f, S);
      for (const g of back) {
        if (g === f || height(g, image) <= TOUCH) continue;
        const q = cross(g, L, mirror(g, image));
        const p = q && cross(f, q, image);
        if (p) add(finish(S, [{ f, p }, { f: g, p: q }]));
      }
    }
    // Ahová csak szórt hang jut, ott a hely közepén át vezet az út
    spots.forEach((s, i) => {
      const f = scene.faces[s.face]!;
      if (marked.some((m) => m.spot === i && m.points[0] === S) || height(f, S) <= TOUCH) return;
      const path = finish(S, [{ f, p: s.at }], true, i);
      if (path) marked.push({ ...path, level: Math.min(path.level, Math.sqrt(Math.max(0, s.share))) });
    });
  }
  const strong = (a: SoundPath, b: SoundPath) => b.level - a.level;
  return [...direct, ...marked.sort(strong), ...other.sort(strong)].slice(0, MAX_PATHS);
}
