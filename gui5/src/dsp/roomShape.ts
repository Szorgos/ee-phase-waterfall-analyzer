/**
 * Szobarajz: tetszőleges alaprajzú szoba (téglalap, L alak, beugró, ferde sarok), falanként ferde mennyezettel.
 *
 * Az alaprajz egyszerű sokszög; az i. fal az i. és az i+1. sarok között van. A mennyezet egy pontban a legalacsonyabb
 * sík, amelyik fölé esik: a vízszintes mennyezet, vagy valamelyik fal ferde síkja. Ahol két ferde sík összeér, az él
 * ebből magától adódik. A fal ívelt is lehet: ilyenkor a két sarka közti körív, amelyet rövid egyenesekkel közelítünk.
 * Helyet nem keres és nem javasol.
 */
import { MIN_LISTENER_DISTANCE, ROOM_LIMITS, type RoomPlace, type RoomPoint } from "@/dsp/roomModes";

export interface RoomCorner {
  x: number;
  y: number;
}

/** Ferde mennyezet egy fal fölött: a falnál `low` magas, onnan `width` méteren emelkedik a belmagasságig. */
export interface CeilingSlope {
  wall: number;
  low: number;
  width: number;
}

/** Ívelt fal: a két sarok közti körív. A sugár legalább a fal fele (félkör). */
export interface WallArc {
  wall: number;
  radius: number;
  /** Kifelé vagy befelé domborodik. */
  out: boolean;
}

/** Átjáró vagy ablak egy egyenes falon; `start`: távolság a fal első sarkától, `sill`: az alja a padlótól (m). */
export interface WallOpening {
  wall: number;
  start: number;
  width: number;
  height: number;
  sill: number;
  window: boolean;
}

export interface RoomShape {
  corners: readonly RoomCorner[];
  arcs?: readonly WallArc[];
  openings?: readonly WallOpening[];
  height: number;
  slopes: readonly CeilingSlope[];
}

export const SHAPE_LIMITS = {
  corners: { min: 3, max: 24 },
  /** Az alaprajz befoglaló mérete (m). */
  extent: { min: 1.5, max: 12 },
  wall: 0.1,
  area: 2,
  slopeWidth: { min: 0.1, max: 8 },
  radius: { min: 0.1, max: 100 },
  opening: { min: 0.3, count: 12 },
} as const;

export type ShapeIssue =
  | { code: "corners"; min: number; max: number }
  | { code: "extent"; min: number; max: number }
  | { code: "wallShort"; wall: number; min: number }
  | { code: "crossing"; walls: [number, number] }
  | { code: "area"; min: number }
  | { code: "height"; min: number; max: number }
  | { code: "slope"; wall: number }
  | { code: "arc"; wall: number }
  | { code: "opening"; index: number }
  | { code: "place"; place: RoomPlace }
  | { code: "tooClose"; place: "left" | "right"; min: number };

/** Előjeles terület: pozitív, ha a sarkok az x → y irányban járnak körbe. */
function signedArea(c: readonly RoomCorner[]): number {
  let s = 0;
  for (let i = 0; i < c.length; i++) {
    const a = c[i]!;
    const b = c[(i + 1) % c.length]!;
    s += a.x * b.y - b.x * a.y;
  }
  return s / 2;
}

/** Az ív legnagyobb eltérése az egyenesektől, amelyekkel közelítjük (m). */
const ARC_ERROR = 0.003;

/** Egy fal pontjai a kezdő- és a végsarokkal együtt; egyenes falnál csak a két sarok. */
export function wallPoints(shape: Pick<RoomShape, "corners" | "arcs">, wall: number): RoomCorner[] {
  const c = shape.corners;
  const a = c[wall]!;
  const b = c[(wall + 1) % c.length]!;
  const arc = shape.arcs?.find((s) => s.wall === wall);
  const len = Math.hypot(b.x - a.x, b.y - a.y);
  if (!arc || len < 1e-6) return [a, b];
  const r = Math.max(arc.radius, len / 2);
  const half = Math.asin(Math.min(1, len / 2 / r));
  const n = Math.min(32, Math.max(4, Math.ceil(half / Math.acos(Math.max(0, 1 - ARC_ERROR / r)))));
  const ux = (b.x - a.x) / len;
  const uy = (b.y - a.y) / len;
  // Kifelé mutató irány: a körbejárás szerint a belső oldal ellentéte
  const side = (Math.sign(signedArea(c)) || 1) * (arc.out ? 1 : -1);
  const out: RoomCorner[] = [a];
  for (let i = 1; i < n; i++) {
    const f = -half + (2 * half * i) / n;
    const along = len / 2 + r * Math.sin(f);
    const off = r * Math.cos(f) - r * Math.cos(half);
    out.push({ x: a.x + ux * along + uy * off * side, y: a.y + uy * along - ux * off * side });
  }
  return [...out, b];
}

/** Az alaprajz körvonala, az ívek egyenesekre bontva. */
export function planOutline(shape: Pick<RoomShape, "corners" | "arcs">): readonly RoomCorner[] {
  if (!shape.arcs?.length) return shape.corners;
  return shape.corners.flatMap((_, i) => wallPoints(shape, i).slice(0, -1));
}

export const shapeArea = (shape: Pick<RoomShape, "corners" | "arcs">): number => Math.abs(signedArea(planOutline(shape)));

/** A fal és a következő fal által bezárt belső szög (fok, 0–360) az egyenes összekötőkkel. */
export function wallAngle(corners: readonly RoomCorner[], wall: number): number {
  const n = corners.length;
  const a = corners[wall]!;
  const b = corners[(wall + 1) % n]!;
  const c = corners[(wall + 2) % n]!;
  const d = (Math.atan2(a.y - b.y, a.x - b.x) - Math.atan2(c.y - b.y, c.x - b.x)) * (Math.sign(signedArea(corners)) || 1);
  return ((d * 180) / Math.PI + 720) % 360;
}

export function shapeBounds(corners: readonly RoomCorner[]): { x0: number; y0: number; x1: number; y1: number } {
  let x0 = Infinity;
  let y0 = Infinity;
  let x1 = -Infinity;
  let y1 = -Infinity;
  for (const p of corners) {
    x0 = Math.min(x0, p.x);
    y0 = Math.min(y0, p.y);
    x1 = Math.max(x1, p.x);
    y1 = Math.max(y1, p.y);
  }
  return { x0, y0, x1, y1 };
}

/** A pont az alaprajzon belül van-e (a határ pontjaira az eredmény nem meghatározott). */
export function insidePlan(corners: readonly RoomCorner[], x: number, y: number): boolean {
  let inside = false;
  for (let i = 0, j = corners.length - 1; i < corners.length; j = i++) {
    const a = corners[i]!;
    const b = corners[j]!;
    if (a.y > y !== b.y > y && x < ((b.x - a.x) * (y - a.y)) / (b.y - a.y) + a.x) inside = !inside;
  }
  return inside;
}

function wallsCross(a: RoomCorner, b: RoomCorner, c: RoomCorner, d: RoomCorner): boolean {
  const side = (p: RoomCorner, q: RoomCorner, r: RoomCorner) => (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
  const s1 = side(a, b, c);
  const s2 = side(a, b, d);
  const s3 = side(c, d, a);
  const s4 = side(c, d, b);
  if (s1 * s2 < 0 && s3 * s4 < 0) return true;
  const on = (p: RoomCorner, q: RoomCorner, r: RoomCorner, s: number) =>
    Math.abs(s) < 1e-9 &&
    Math.min(p.x, q.x) - 1e-9 <= r.x &&
    r.x <= Math.max(p.x, q.x) + 1e-9 &&
    Math.min(p.y, q.y) - 1e-9 <= r.y &&
    r.y <= Math.max(p.y, q.y) + 1e-9;
  return on(a, b, c, s1) || on(a, b, d, s2) || on(c, d, a, s3) || on(c, d, b, s4);
}

export function validateShape(shape: RoomShape): ShapeIssue[] {
  const c = shape.corners;
  const n = c.length;
  const L = SHAPE_LIMITS;
  const issues: ShapeIssue[] = [];
  if (n < L.corners.min || n > L.corners.max || c.some((p) => !Number.isFinite(p.x) || !Number.isFinite(p.y))) {
    return [{ code: "corners", min: L.corners.min, max: L.corners.max }];
  }
  const arcs = shape.arcs ?? [];
  const R = L.radius;
  for (const s of arcs) {
    const ok = Number.isInteger(s.wall) && s.wall >= 0 && s.wall < n && s.radius >= R.min && s.radius <= R.max && arcs.filter((o) => o.wall === s.wall).length === 1;
    if (!ok) return [{ code: "arc", wall: s.wall }];
  }
  const line = planOutline(shape);
  const m = line.length;
  const b = shapeBounds(line);
  const ext = [b.x1 - b.x0, b.y1 - b.y0];
  if (Math.min(...ext) < L.extent.min || Math.max(...ext) > L.extent.max) {
    issues.push({ code: "extent", min: L.extent.min, max: L.extent.max });
  }
  const H = ROOM_LIMITS.height;
  if (!(shape.height >= H.min && shape.height <= H.max)) issues.push({ code: "height", min: H.min, max: H.max });
  for (let i = 0; i < n; i++) {
    const p = c[i]!;
    const q = c[(i + 1) % n]!;
    if (Math.hypot(q.x - p.x, q.y - p.y) < L.wall) issues.push({ code: "wallShort", wall: i, min: L.wall });
  }
  for (let i = 0; i < m; i++) {
    for (let j = i + 2; j < m; j++) {
      if (i === 0 && j === m - 1) continue; // szomszédos falak közös sarokkal
      if (wallsCross(line[i]!, line[i + 1]!, line[j]!, line[(j + 1) % m]!)) issues.push({ code: "crossing", walls: [i, j] });
    }
  }
  if (issues.length === 0 && shapeArea(shape) < L.area) issues.push({ code: "area", min: L.area });
  (shape.openings ?? []).forEach((o, index) => {
    const a = c[o.wall];
    const b = c[(o.wall + 1) % n];
    const len = a && b ? Math.hypot(b.x - a.x, b.y - a.y) : 0;
    const ok =
      index < L.opening.count &&
      len > 0 &&
      !arcs.some((s) => s.wall === o.wall) &&
      [o.start, o.width, o.height, o.sill].every(Number.isFinite) &&
      o.width >= L.opening.min - 1e-9 &&
      o.height >= L.opening.min - 1e-9 &&
      o.start >= -1e-9 &&
      o.start + o.width <= len + 1e-6 &&
      o.sill >= 0 &&
      o.sill + o.height <= shape.height + 1e-6;
    if (!ok) issues.push({ code: "opening", index });
  });
  const seen = new Set<number>();
  for (const s of shape.slopes) {
    const ok =
      Number.isInteger(s.wall) &&
      s.wall >= 0 &&
      s.wall < n &&
      !seen.has(s.wall) &&
      s.low >= 0 &&
      s.low < shape.height &&
      s.width >= L.slopeWidth.min &&
      s.width <= L.slopeWidth.max;
    if (!ok) issues.push({ code: "slope", wall: s.wall });
    seen.add(s.wall);
  }
  return issues;
}

/** A mennyezet magassága az alaprajz egy pontja fölött. Egyszer előkészítve, sokszor hívható. */
export function ceilingOf(shape: RoomShape): (x: number, y: number) => number {
  const c = shape.corners;
  const n = c.length;
  const turn = Math.sign(signedArea(c)) || 1;
  const convex = (i: number): boolean => {
    const p = c[(i + n - 1) % n]!;
    const q = c[i % n]!;
    const r = c[(i + 1) % n]!;
    return ((q.x - p.x) * (r.y - q.y) - (q.y - p.y) * (r.x - q.x)) * turn > 0;
  };
  const planes = shape.slopes.map((s) => {
    const a = c[s.wall]!;
    const b = c[(s.wall + 1) % n]!;
    const len = Math.hypot(b.x - a.x, b.y - a.y);
    const ux = (b.x - a.x) / len;
    const uy = (b.y - a.y) / len;
    // Kifelé álló (domború) saroknál a sík túlnyúlik a falon, így a szomszédos ferde síkkal éllé ér össze;
    // beugró saroknál a fal végén véget ér
    return {
      a,
      ux,
      uy,
      nx: -uy * turn,
      ny: ux * turn,
      from: convex(s.wall) ? -s.width : 0,
      to: len + (convex(s.wall + 1) ? s.width : 0),
      // Kifelé ívelt fal: az egyenes és az ív között a mennyezet végig az alacsony magasságban marad
      behind: shape.arcs?.some((o) => o.wall === s.wall && o.out) ? len / 2 : 0,
      low: s.low,
      rise: (shape.height - s.low) / s.width,
    };
  });
  return (x, y) => {
    let h = shape.height;
    for (const p of planes) {
      const dx = x - p.a.x;
      const dy = y - p.a.y;
      const along = dx * p.ux + dy * p.uy;
      const off = dx * p.nx + dy * p.ny;
      if (off < -p.behind - 1e-9 || along < p.from - 1e-9 || along > p.to + 1e-9) continue;
      h = Math.min(h, p.low + Math.max(0, off) * p.rise);
    }
    return h;
  };
}

/** A hangfalak és a hallgató helyének hibái: a szobán (és a ferde mennyezet alatt) belül, egymástól elég messze. */
export function validatePlaces(shape: RoomShape, at: Record<RoomPlace, RoomPoint>): ShapeIssue[] {
  const ceiling = ceilingOf(shape);
  const issues: ShapeIssue[] = [];
  const line = planOutline(shape);
  const good = (p: RoomPoint) =>
    [p.x, p.y, p.z].every(Number.isFinite) && insidePlan(line, p.x, p.y) && p.z >= 0 && p.z <= ceiling(p.x, p.y);
  for (const place of ["left", "right", "listener"] as const) if (!good(at[place])) issues.push({ code: "place", place });
  if (issues.length > 0) return issues;
  for (const place of ["left", "right"] as const) {
    const s = at[place];
    const l = at.listener;
    if (Math.hypot(s.x - l.x, s.y - l.y, s.z - l.z) < MIN_LISTENER_DISTANCE) {
      issues.push({ code: "tooClose", place, min: MIN_LISTENER_DISTANCE });
    }
  }
  return issues;
}

/** Téglalap alaprajz az elülső-bal saroktól; a falak sorrendje: elülső, jobb, hátsó, bal. */
export function rectangleShape(width: number, depth: number, height: number): RoomShape {
  return {
    corners: [
      { x: 0, y: 0 },
      { x: width, y: 0 },
      { x: width, y: depth },
      { x: 0, y: depth },
    ],
    height,
    slopes: [],
  };
}
