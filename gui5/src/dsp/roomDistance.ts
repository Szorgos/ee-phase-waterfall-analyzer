/**
 * Egy pont (hangfal, hallgató) helye a falaktól mérve, bármilyen alakú szobában: a két legközelebbi, egymással nem
 * párhuzamos egyenes fal távolsága. A távolság a falra merőleges; ívelt falhoz nem mérünk.
 */
import { insidePlan, planOutline, type RoomCorner, type RoomShape } from "@/dsp/roomShape";

/** Ennél közelebb nem tehető a falhoz (m), mint húzáskor. */
export const WALL_MARGIN = 0.05;
/** Két fal akkor mér külön irányt, ha legalább 30 fokot zárnak be. */
const MIN_CROSS = 0.5;

export interface WallDistance {
  wall: number;
  distance: number;
  /** A merőleges talppontja a fal vonalán. */
  foot: RoomCorner;
  /** Meddig állítható, ha a másik fal távolsága megmarad (m). */
  min: number;
  max: number;
}

interface WallLine {
  a: RoomCorner;
  ux: number;
  uy: number;
  len: number;
}

function wallLine(shape: RoomShape, wall: number): WallLine | null {
  const c = shape.corners;
  const a = c[wall];
  const b = c[(wall + 1) % c.length];
  if (!a || !b || shape.arcs?.some((s) => s.wall === wall)) return null;
  const len = Math.hypot(b.x - a.x, b.y - a.y);
  return len > 0 ? { a, ux: (b.x - a.x) / len, uy: (b.y - a.y) / len, len } : null;
}

/** A pont és a fal vonala: a talppont a fal mentén (m), és a falból a pont felé mutató egységvektor. */
function measure(l: WallLine, p: RoomCorner) {
  const dx = p.x - l.a.x;
  const dy = p.y - l.a.y;
  const along = dx * l.ux + dy * l.uy;
  const cross = l.ux * dy - l.uy * dx;
  const s = cross < 0 ? -1 : 1;
  return { along, distance: Math.abs(cross), nx: -l.uy * s, ny: l.ux * s, foot: { x: l.a.x + l.ux * along, y: l.a.y + l.uy * along } };
}

/** Szabad-e az út a talppont és a pont között: egy másik falon át nem mérünk. */
function clear(outline: readonly RoomCorner[], p: RoomCorner, foot: RoomCorner): boolean {
  for (let i = 1; i < 24; i++) {
    const t = i / 24;
    if (!insidePlan(outline, foot.x + (p.x - foot.x) * t, foot.y + (p.y - foot.y) * t)) return false;
  }
  return true;
}

/** A két fal, amelytől a pontot mérjük, a sorszámuk sorrendjében; kevesebb, ha nincs két alkalmas fal. */
export function nearestWalls(shape: RoomShape, p: RoomCorner): number[] {
  const outline = planOutline(shape);
  const seen = shape.corners
    .flatMap((_, wall) => {
      const l = wallLine(shape, wall);
      if (!l) return [];
      const m = measure(l, p);
      return m.along >= 0 && m.along <= l.len && clear(outline, p, m.foot) ? [{ wall, l, d: m.distance }] : [];
    })
    .sort((x, y) => x.d - y.d);
  const first = seen[0];
  if (!first) return [];
  const second = seen.find((s) => Math.abs(s.l.ux * first.l.uy - s.l.uy * first.l.ux) >= MIN_CROSS);
  return (second ? [first.wall, second.wall] : [first.wall]).sort((x, y) => x - y);
}

/** Merre mozog a pont, ha az egyik fal távolsága változik: a másik fallal párhuzamosan, társ nélkül merőlegesen. */
function slide(l: WallLine, other: WallLine | null, p: RoomCorner) {
  const m = measure(l, p);
  const [dx, dy] = other ? [other.ux, other.uy] : [m.nx, m.ny];
  const rate = dx * m.nx + dy * m.ny;
  return Math.abs(rate) < 1e-6 ? null : { m, dx: dx / rate, dy: dy / rate };
}

/** Az első fal, amelybe a pontból a megadott irányba indulva ütközünk (az irányvektor hosszában). */
function reach(outline: readonly RoomCorner[], p: RoomCorner, dx: number, dy: number): number {
  let best = Infinity;
  outline.forEach((a, i) => {
    const b = outline[(i + 1) % outline.length]!;
    const ex = b.x - a.x;
    const ey = b.y - a.y;
    const det = dx * ey - dy * ex;
    if (Math.abs(det) < 1e-9) return;
    const t = ((a.x - p.x) * ey - (a.y - p.y) * ex) / det;
    const u = ((a.x - p.x) * dy - (a.y - p.y) * dx) / det;
    if (t > 1e-9 && u >= -1e-9 && u <= 1 + 1e-9) best = Math.min(best, t);
  });
  return best;
}

export function wallDistances(shape: RoomShape, p: RoomCorner, walls: readonly number[] = nearestWalls(shape, p)): WallDistance[] {
  const outline = planOutline(shape);
  return walls.flatMap((wall) => {
    const l = wallLine(shape, wall);
    const other = walls.find((o) => o !== wall);
    const s = l && slide(l, other === undefined ? null : wallLine(shape, other), p);
    if (!s) return [];
    const d = s.m.distance;
    const min = Math.ceil((d - reach(outline, p, -s.dx, -s.dy) + WALL_MARGIN) * 100 - 1e-6) / 100;
    const max = Math.floor((d + reach(outline, p, s.dx, s.dy) - WALL_MARGIN) * 100 + 1e-6) / 100;
    return [{ wall, distance: d, foot: s.m.foot, min: Math.max(0, Math.min(min, d)), max: Math.max(max, d) }];
  });
}

/** A pont új helye, ha a megadott faltól `distance` méterre kerül, és a másik fal távolsága nem változik. */
export function atDistance(shape: RoomShape, p: RoomCorner, walls: readonly number[], wall: number, distance: number): RoomCorner {
  const l = wallLine(shape, wall);
  const other = walls.find((o) => o !== wall);
  const s = l && slide(l, other === undefined ? null : wallLine(shape, other), p);
  if (!s) return { x: p.x, y: p.y };
  const by = distance - s.m.distance;
  return { x: p.x + s.dx * by, y: p.y + s.dy * by };
}
