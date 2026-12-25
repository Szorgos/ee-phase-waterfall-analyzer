/**
 * Első visszaverődések egy téglalap alakú szobában, tükörforrással, és az ebből adódó panelhelyek.
 *
 * - A beállított hangfalakról a beállított hallgatóhoz számol. Helyet nem keres, áthelyezést nem javasol.
 * - A szint csak az úthosszból adódik (1/r): a hangfal iránya, a bútor és a fal saját elnyelése nincs benne.
 * - A visszaverődés helye nem függ a frekvenciától. Kb. `panelLimitHz` alatt viszont a panel kisebb a hullámhossznál.
 */
import { SPEED_OF_SOUND, type RoomLayout, type RoomPoint } from "@/dsp/roomModes";
import { wallLength, type RoomOpening, type RoomWall } from "@/dsp/roomOpening";

export type RoomSurface = RoomWall | "ceiling" | "floor";
export type ReflectionStrength = "strong" | "medium" | "weak";
export type RoomSpeaker = "left" | "right";

/** A panel szélessége (m), és a fele: ennyi kerül a visszaverődési pont két oldalára. */
export const PANEL_WIDTH = 0.6;
const HALF = PANEL_WIDTH / 2;
/** E frekvencia alatt a panel keskenyebb a hullámhossznál, ezért kevesebbet érhet (Hz). */
export const panelLimitHz = SPEED_OF_SOUND / PANEL_WIDTH;

/** Az erősségi fokozatok határa a közvetlen hanghoz képest (dB). Rajzolási döntés, nem mérésből jön. */
export const STRONG_DB = -6;
export const MEDIUM_DB = -12;

export const strengthOf = (levelDb: number): ReflectionStrength =>
  levelDb >= STRONG_DB ? "strong" : levelDb >= MEDIUM_DB ? "medium" : "weak";

export interface Reflection {
  surface: RoomSurface;
  speaker: RoomSpeaker;
  point: RoomPoint;
  /** Hely a fal mentén (m): az elülső és a hátsó falon a bal faltól, minden más felületen az elülső faltól. */
  along: number;
  /** A beesési szög koszinusza a felület merőlegesétől. */
  cosAngle: number;
  /** Ennyivel később ér a hallgatóhoz a közvetlen hangnál (ms). */
  delayMs: number;
  /** Szint a közvetlen hanghoz képest (dB), legfeljebb 0. */
  levelDb: number;
  /** A pont nyílásra esik: ott nincs fal. */
  inOpening: boolean;
}

/** Egy panel (vagy szőnyeg) helye: egy vagy két visszaverődési pont, a körülöttük lévő sávval. */
export interface PanelPlace {
  surface: RoomSurface;
  points: Reflection[];
  /** Az erősebb pont adatai. */
  levelDb: number;
  cosAngle: number;
  strength: ReflectionStrength;
  /** A leghamarabb érkező pont késése (ms). */
  delayMs: number;
  /** Falon: a sáv eleje és vége a fal mentén (m). Mennyezeten és padlón az y irányú kiterjedés. */
  from: number;
  to: number;
  /** Mennyezeten és padlón az x irányú kiterjedés (m). */
  xFrom?: number;
  xTo?: number;
}

export interface PanelPlan {
  /** Erősség szerint csökkenő sorrendben; azonos szintnél a hamarabb érkező van elöl. */
  places: PanelPlace[];
  /** Minden visszaverődés, a nyílásra esők is. */
  reflections: Reflection[];
}

const SURFACES: ReadonlyArray<{ surface: RoomSurface; axis: keyof RoomPoint; at: "width" | "depth" | "height" | null }> = [
  { surface: "front", axis: "y", at: null },
  { surface: "right", axis: "x", at: "width" },
  { surface: "back", axis: "y", at: "depth" },
  { surface: "left", axis: "x", at: null },
  { surface: "ceiling", axis: "z", at: "height" },
  { surface: "floor", axis: "z", at: null },
];

const isWall = (s: RoomSurface): s is RoomWall => s !== "ceiling" && s !== "floor";
const distance = (a: RoomPoint, b: RoomPoint) => Math.hypot(a.x - b.x, a.y - b.y, a.z - b.z);

/** A nyílás ebben a magasságban megszakítja a falat. */
const cuts = (o: RoomOpening, wall: RoomWall, z: number) => o.wall === wall && z <= o.height;

/** Egy hangfal visszaverődése egy felületről; `null`, ha a hangfal és a hallgató is a felületen van. */
function reflect(layout: RoomLayout, speaker: RoomSpeaker, index: number, openings: readonly RoomOpening[]): Reflection | null {
  const { surface, axis, at } = SURFACES[index]!;
  const wallAt = at ? layout.room[at] : 0;
  const source = layout[speaker];
  const ear = layout.listener;
  const image: RoomPoint = { ...source, [axis]: 2 * wallAt - source[axis] };
  const normal = Math.abs(ear[axis] - image[axis]);
  const direct = distance(source, ear);
  const path = distance(image, ear);
  if (normal < 1e-9 || direct < 1e-9) return null;
  const t = (wallAt - image[axis]) / (ear[axis] - image[axis]);
  const mix = (k: keyof RoomPoint) => (k === axis ? wallAt : image[k] + (ear[k] - image[k]) * t);
  const point: RoomPoint = { x: mix("x"), y: mix("y"), z: mix("z") };
  const along = surface === "front" || surface === "back" ? point.x : point.y;
  return {
    surface,
    speaker,
    point,
    along,
    cosAngle: normal / path,
    delayMs: Math.max(0, ((path - direct) / SPEED_OF_SOUND) * 1000),
    levelDb: 20 * Math.log10(direct / path),
    inOpening:
      isWall(surface) &&
      openings.some((o) => cuts(o, surface, point.z) && along >= o.start && along <= o.start + o.width),
  };
}

/** Az ép falszakasz a pont körül: a nyílások és a fal vége határolja. */
function solidAround(layout: RoomLayout, r: Reflection, openings: readonly RoomOpening[]): [number, number] {
  const wall = r.surface as RoomWall;
  let from = 0;
  let to = wallLength(layout.room, wall);
  for (const o of openings) {
    if (!cuts(o, wall, r.point.z)) continue;
    if (o.start + o.width <= r.along) from = Math.max(from, o.start + o.width);
    else to = Math.min(to, o.start);
  }
  return [from, to];
}

function toPlace(points: Reflection[], span: [number, number], x?: [number, number]): PanelPlace {
  const top = points.reduce((a, b) => (b.levelDb > a.levelDb ? b : a));
  return {
    surface: top.surface,
    points,
    levelDb: top.levelDb,
    cosAngle: top.cosAngle,
    strength: strengthOf(top.levelDb),
    delayMs: Math.min(...points.map((p) => p.delayMs)),
    from: span[0],
    to: span[1],
    ...(x ? { xFrom: x[0], xTo: x[1] } : {}),
  };
}

/** A sáv a pontok körül, `min` és `max` közé vágva. */
const band = (values: number[], min: number, max: number): [number, number] => [
  Math.max(min, Math.min(...values) - HALF),
  Math.min(max, Math.max(...values) + HALF),
];

/**
 * A két hangfal összes első visszaverődése és a panelhelyek. Két pont akkor kerül egy helyre, ha a sávjuk összeér, és
 * nincs közöttük nyílás. Nyílásra eső pontból nem lesz hely, a nyílásba lógó sáv a nyílás szélénél véget ér.
 */
export function panelPlan(layout: RoomLayout, openings: readonly RoomOpening[] = []): PanelPlan {
  const { room } = layout;
  const reflections: Reflection[] = [];
  const places: PanelPlace[] = [];
  SURFACES.forEach(({ surface }, i) => {
    const found = (["left", "right"] as const)
      .map((s) => reflect(layout, s, i, openings))
      .filter((r): r is Reflection => r !== null);
    reflections.push(...found);
    const points = found.filter((r) => !r.inOpening).sort((a, b) => a.along - b.along);
    const [a, b] = points;
    if (!a) return;
    if (!isWall(surface)) {
      const near =
        b && Math.abs(a.point.x - b.point.x) <= PANEL_WIDTH + 1e-9 && Math.abs(a.point.y - b.point.y) <= PANEL_WIDTH + 1e-9;
      for (const g of near ? [[a, b]] : points.map((p) => [p])) {
        const ys = band(g.map((p) => p.point.y), 0, room.depth);
        places.push(toPlace(g, ys, band(g.map((p) => p.point.x), 0, room.width)));
      }
      return;
    }
    const spanA = solidAround(layout, a, openings);
    const spanB = b && solidAround(layout, b, openings);
    if (b && spanB && b.along - a.along <= PANEL_WIDTH + 1e-9 && b.along <= spanA[1] && a.along >= spanB[0]) {
      places.push(toPlace([a, b], band([a.along, b.along], Math.max(spanA[0], spanB[0]), Math.min(spanA[1], spanB[1]))));
      return;
    }
    places.push(toPlace([a], band([a.along], ...spanA)));
    if (b && spanB) places.push(toPlace([b], band([b.along], ...spanB)));
  });
  places.sort((p, q) => {
    const d = q.levelDb - p.levelDb;
    return Math.abs(d) > 1e-9 ? d : p.delayMs - q.delayMs;
  });
  return { places, reflections };
}

/**
 * Az első kioltás frekvenciája (Hz): a visszavert hang fél periódussal késik, merev falat feltételezve. `null`, ha a
 * hallható sáv fölött van (a hangfal vagy a hallgató szinte a falon áll).
 */
export function firstNullHz(delayMs: number): number | null {
  const f = 1000 / (2 * delayMs);
  return f <= 20000 ? f : null;
}

export interface PlaceDistance {
  /** Honnan mérjük: a közelebbi sarok, illetve fal. */
  from: "leftCorner" | "rightCorner" | "frontWall" | "backWall";
  /** Egész centiméter, a pontok sorrendjében. */
  cm: number[];
}

/** Hol vannak a pontok, a közelebbi saroktól vagy faltól mérve; a mennyezeten és a padlón mindig az elülső faltól. */
export function placeDistance(room: RoomLayout["room"], place: PanelPlace): PlaceDistance {
  const mid = (place.from + place.to) / 2;
  const cm = (f: (v: number) => number) => place.points.map((p) => Math.round(f(p.along) * 100));
  if (!isWall(place.surface)) return { from: "frontWall", cm: cm((v) => v) };
  if (place.surface === "front" || place.surface === "back") {
    return mid > room.width / 2
      ? { from: "rightCorner", cm: cm((v) => room.width - v) }
      : { from: "leftCorner", cm: cm((v) => v) };
  }
  return mid <= room.depth / 2 ? { from: "frontWall", cm: cm((v) => v) } : { from: "backWall", cm: cm((v) => room.depth - v) };
}
