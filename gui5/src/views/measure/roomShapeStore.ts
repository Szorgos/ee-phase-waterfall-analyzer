/**
 * „Bármilyen alak · 3D” Szobarajz: a szoba alakja, a falak, a helyek, az anyagok és a bútorok. A böngésző tárában él, a
 * motornak nem küld semmit. A téglalap szoba rajza (`roomPlanStore`) ettől független, és változatlan marad.
 */
import { create } from "zustand";
import {
  CEILING_MATERIALS,
  FLOOR_MATERIALS,
  FURNITURE,
  FURNITURE_KINDS,
  WALL_MATERIALS,
  type FurnitureKind,
  type PlacedFurniture,
  type RoomMaterial,
} from "@/dsp/roomFurnish";
import { ROOM_LIMITS, type RoomPlace, type RoomPoint } from "@/dsp/roomModes";
import {
  ceilingOf,
  insidePlan,
  planOutline,
  rectangleShape,
  SHAPE_LIMITS,
  shapeBounds,
  validateShape,
  wallAngle,
  wallPoints,
  type CeilingSlope,
  type RoomCorner,
  type RoomShape,
  type WallArc,
} from "@/dsp/roomShape";
import { planLayout, useRoomPlanStore, type RoomPlanChannel } from "@/views/measure/roomPlanStore";

export const ROOM_SHAPE_STORAGE_KEY = "aqulify_room_shape";
export const MAX_FURNITURE = 24;
/** A húzás rácsa, és ekkora eltérésen belül igazodik a sarok a szomszédai vonalára (m). */
export const SHAPE_SNAP = 0.05;
const ALIGN_SNAP = 0.12;
/** Az új ferde mennyezet kezdőértékei (m). */
const NEW_SLOPE = { low: 1.3, width: 1.5 };

export type ShapeStage = "plan" | "3d";

export interface ShapeRoom {
  shape: RoomShape;
  places: Record<RoomPlace, RoomPoint>;
  /** Falanként eltérő anyag; `null`: az alapanyag (`wall`). */
  walls: (RoomMaterial | null)[];
  wall: RoomMaterial;
  floor: RoomMaterial;
  ceiling: RoomMaterial;
  furniture: PlacedFurniture[];
  channel: RoomPlanChannel;
}

const snap = (v: number) => Math.round(v / SHAPE_SNAP) * SHAPE_SNAP;
const cm = (v: number) => Math.round(v * 100) / 100;

/** A pont a szobán belül, a ferde mennyezet alatt; a kívül lévő a legközelebbi belső pontra kerül. */
export function keepInside(shape: RoomShape, p: RoomPoint, margin = 0.05): RoomPoint {
  const c = planOutline(shape);
  let { x, y } = p;
  const free = (px: number, py: number) => insidePlan(c, px, py);
  if (!free(x, y)) {
    // A fal legközelebbi pontja, onnan egy kicsit befelé
    let best = Infinity;
    let to = { x, y };
    for (let i = 0; i < c.length; i++) {
      const a = c[i]!;
      const b = c[(i + 1) % c.length]!;
      const l2 = (b.x - a.x) ** 2 + (b.y - a.y) ** 2;
      const t = l2 > 0 ? Math.max(0, Math.min(1, ((x - a.x) * (b.x - a.x) + (y - a.y) * (b.y - a.y)) / l2)) : 0;
      const qx = a.x + (b.x - a.x) * t;
      const qy = a.y + (b.y - a.y) * t;
      const d = Math.hypot(x - qx, y - qy);
      if (d >= best) continue;
      const len = Math.sqrt(l2) || 1;
      const n = [-(b.y - a.y) / len, (b.x - a.x) / len] as const;
      for (const s of [1, -1]) {
        for (const along of [0, margin, -margin]) {
          const ix = qx + n[0] * margin * s + ((b.x - a.x) / len) * along;
          const iy = qy + n[1] * margin * s + ((b.y - a.y) / len) * along;
          if (free(ix, iy)) {
            best = d;
            to = { x: ix, y: iy };
          }
        }
      }
    }
    x = to.x;
    y = to.y;
  }
  const top = Math.max(0, ceilingOf(shape)(x, y) - 0.02);
  return { x: cm(x), y: cm(y), z: cm(Math.min(Math.max(p.z, 0), top)) };
}

/** A sarok helye húzáskor: 5 cm-es rács, és derékszögre igazodás a két szomszédjához. */
export function snapCorner(corners: readonly RoomCorner[], index: number, to: RoomCorner): RoomCorner {
  const n = corners.length;
  const near = [corners[(index + n - 1) % n]!, corners[(index + 1) % n]!];
  const pick = (v: number, options: number[]) => {
    const o = options.find((k) => Math.abs(k - v) <= ALIGN_SNAP);
    return o ?? snap(v);
  };
  return { x: cm(pick(to.x, near.map((p) => p.x))), y: cm(pick(to.y, near.map((p) => p.y))) };
}

/** A téglalap szobából induló rajz. */
export function fromRectangle(): ShapeRoom {
  const plan = useRoomPlanStore.getState();
  const { room, left, right, listener } = planLayout(plan);
  return {
    shape: rectangleShape(room.width, room.depth, room.height),
    places: { left, right, listener },
    walls: [null, null, null, null],
    wall: "plaster",
    floor: "laminate",
    ceiling: "plaster",
    furniture: [],
    channel: plan.channel,
  };
}

/** L alak a mostani befoglaló méretből: a hátsó-jobb negyed hiányzik. */
export function lShape(shape: RoomShape): RoomCorner[] {
  const { x0, y0, x1, y1 } = shapeBounds(shape.corners);
  const mx = cm(snap(x0 + (x1 - x0) * 0.6));
  const my = cm(snap(y0 + (y1 - y0) * 0.6));
  return [
    { x: x0, y: y0 },
    { x: x1, y: y0 },
    { x: x1, y: my },
    { x: mx, y: my },
    { x: mx, y: y1 },
    { x: x0, y: y1 },
  ];
}

export type ShapeKind = "rect" | "l" | "custom";

export function shapeKind(corners: readonly RoomCorner[], arcs: readonly WallArc[] = []): ShapeKind {
  if (arcs.length > 0) return "custom";
  const n = corners.length;
  const square = corners.every((p, i) => {
    const q = corners[(i + 1) % n]!;
    return Math.abs(p.x - q.x) < 1e-6 || Math.abs(p.y - q.y) < 1e-6;
  });
  if (square && n === 4) return "rect";
  return square && n === 6 ? "l" : "custom";
}

const isObj = (v: unknown): v is Record<string, unknown> => typeof v === "object" && v !== null;
const num = (v: unknown): v is number => typeof v === "number" && Number.isFinite(v);

/** A tárolt rajz; hibás alaknál `null`, hibás bútor és anyag kimarad. */
export function readShapeRoom(): ShapeRoom | null {
  try {
    const o: unknown = JSON.parse(localStorage.getItem(ROOM_SHAPE_STORAGE_KEY) ?? "null");
    if (!isObj(o) || !isObj(o.shape) || !isObj(o.places)) return null;
    const s = o.shape;
    if (!Array.isArray(s.corners) || !num(s.height)) return null;
    const corners = (s.corners as unknown[]).map((c) => (isObj(c) && num(c.x) && num(c.y) ? { x: c.x, y: c.y } : null));
    if (corners.some((c) => c === null)) return null;
    const slopes = (Array.isArray(s.slopes) ? (s.slopes as unknown[]) : []).flatMap((v): CeilingSlope[] =>
      isObj(v) && num(v.wall) && num(v.low) && num(v.width) ? [{ wall: v.wall, low: v.low, width: v.width }] : []
    );
    const arcs = (Array.isArray(s.arcs) ? (s.arcs as unknown[]) : []).flatMap((v): WallArc[] =>
      isObj(v) && num(v.wall) && num(v.radius) ? [{ wall: v.wall, radius: v.radius, out: v.out !== false }] : []
    );
    const shape: RoomShape = { corners: corners as RoomCorner[], height: s.height, slopes, ...(arcs.length > 0 ? { arcs } : {}) };
    if (validateShape(shape).length > 0) return null;
    const places = {} as Record<RoomPlace, RoomPoint>;
    for (const place of ["left", "right", "listener"] as const) {
      const p = o.places[place];
      if (!isObj(p) || !num(p.x) || !num(p.y) || !num(p.z)) return null;
      places[place] = keepInside(shape, { x: p.x, y: p.y, z: p.z });
    }
    const one = (v: unknown, list: readonly RoomMaterial[], fallback: RoomMaterial) => list.find((m) => m === v) ?? fallback;
    const walls = Array.isArray(o.walls) ? (o.walls as unknown[]) : [];
    const furniture = (Array.isArray(o.furniture) ? (o.furniture as unknown[]) : []).flatMap((v): PlacedFurniture[] => {
      if (!isObj(v) || !num(v.x) || !num(v.y)) return [];
      const kind = FURNITURE_KINDS.find((k) => k === v.kind);
      if (!kind) return [];
      return [{ kind, x: v.x, y: v.y, turn: num(v.turn) ? v.turn : 0, ...(num(v.width) ? { width: v.width } : {}) }];
    });
    return {
      shape,
      places,
      walls: shape.corners.map((_, i) => WALL_MATERIALS.find((m) => m === walls[i]) ?? null),
      wall: one(o.wall, WALL_MATERIALS, "plaster"),
      floor: one(o.floor, FLOOR_MATERIALS, "laminate"),
      ceiling: one(o.ceiling, CEILING_MATERIALS, "plaster"),
      furniture: furniture.slice(0, MAX_FURNITURE),
      channel: o.channel === "left" || o.channel === "right" ? o.channel : "both",
    };
  } catch {
    return null;
  }
}

interface ShapeState extends ShapeRoom {
  /** A Szobarajz melyik módja látszik; mentődik. */
  active: boolean;
  stage: ShapeStage;
  dragging: boolean;
  /** A kijelölt fal és bútor sorszáma; nem mentődik. */
  selectedWall: number;
  selectedFurniture: number | null;
  setActive: (on: boolean) => void;
  setStage: (stage: ShapeStage) => void;
  setDragging: (on: boolean) => void;
  selectWall: (wall: number) => void;
  selectFurniture: (index: number | null) => void;
  setHeight: (height: number) => void;
  usePreset: (kind: "rect" | "l") => void;
  /** Igaz, ha az új hely érvényes alakot ad; különben semmi nem változik. */
  moveCorner: (index: number, to: RoomCorner) => boolean;
  /** Új sarok a falon, `at` arányban (0–1). A két fél a régi fal beállításait örökli. */
  splitWall: (wall: number, at?: number) => void;
  removeCorner: (index: number) => void;
  /** A fal hossza: a túlsó vége és a hozzá merőlegesen csatlakozó fal vele tolódik. */
  setWallLength: (wall: number, length: number) => boolean;
  /** A következő fal szöge (fok): a következő fal a közös sarok körül fordul, a hossza megmarad. */
  setWallAngle: (wall: number, degrees: number) => boolean;
  /** Ívelt fal; `null`: egyenes. Az új ív sugara a fal hosszához igazodik. */
  setArc: (wall: number, patch: Partial<Omit<WallArc, "wall">> | null) => boolean;
  setSlope: (wall: number, patch: Partial<Omit<CeilingSlope, "wall">> | null) => void;
  setWallMaterial: (wall: number, material: RoomMaterial | null) => void;
  setMaterial: (which: "wall" | "floor" | "ceiling", material: RoomMaterial) => void;
  movePlace: (place: RoomPlace, to: RoomPoint) => void;
  addFurniture: (kind: FurnitureKind) => void;
  updateFurniture: (index: number, patch: Partial<Omit<PlacedFurniture, "kind">>) => void;
  removeFurniture: (index: number) => void;
  setChannel: (channel: RoomPlanChannel) => void;
}

const ACTIVE_KEY = "aqulify_room_shape_active";

export const useRoomShapeStore = create<ShapeState>((set, get) => {
  const save = () => {
    const { shape, places, walls, wall, floor, ceiling, furniture, channel, dragging, active } = get();
    if (dragging) return;
    try {
      localStorage.setItem(ACTIVE_KEY, active ? "1" : "0");
      if (active || localStorage.getItem(ROOM_SHAPE_STORAGE_KEY) !== null) {
        localStorage.setItem(ROOM_SHAPE_STORAGE_KEY, JSON.stringify({ shape, places, walls, wall, floor, ceiling, furniture, channel }));
      }
    } catch {
      // Figyelmen kívül hagyható (privát ablak, tiltott tár)
    }
  };
  const update = (patch: Partial<ShapeState>) => {
    set(patch);
    save();
  };
  /** Új alak: csak érvényes kerül be; a helyek a szobán belül maradnak. */
  const reshape = (shape: RoomShape, extra: Partial<ShapeState> = {}): boolean => {
    if (validateShape(shape).length > 0) return false;
    const { places, furniture } = get();
    const next = {} as Record<RoomPlace, RoomPoint>;
    for (const place of ["left", "right", "listener"] as const) next[place] = keepInside(shape, places[place]);
    const kept = furniture.map((f) => {
      const p = keepInside(shape, { x: f.x, y: f.y, z: 0 });
      return p.x === f.x && p.y === f.y ? f : { ...f, x: p.x, y: p.y };
    });
    update({ shape, places: next, furniture: kept, ...extra });
    return true;
  };
  const stored = readShapeRoom();
  let active = false;
  try {
    active = localStorage.getItem(ACTIVE_KEY) === "1" && stored !== null;
  } catch {
    // Figyelmen kívül hagyható
  }
  return {
    ...(stored ?? fromRectangle()),
    active,
    stage: "3d",
    dragging: false,
    selectedWall: 0,
    selectedFurniture: null,
    setActive: (on) => {
      let first = false;
      try {
        first = on && localStorage.getItem(ROOM_SHAPE_STORAGE_KEY) === null;
      } catch {
        // Figyelmen kívül hagyható
      }
      update({ active: on, dragging: false, ...(first ? { ...fromRectangle(), selectedWall: 0, selectedFurniture: null } : {}) });
    },
    setStage: (stage) => set({ stage }),
    setDragging: (dragging) => update({ dragging }),
    selectWall: (selectedWall) => set({ selectedWall }),
    selectFurniture: (selectedFurniture) => set({ selectedFurniture }),
    setHeight: (height) => {
      const { shape } = get();
      const H = ROOM_LIMITS.height;
      const h = Math.min(Math.max(height, H.min), H.max);
      reshape({ ...shape, height: h, slopes: shape.slopes.map((s) => ({ ...s, low: Math.min(s.low, cm(h - 0.1)) })) });
    },
    usePreset: (kind) => {
      const { shape } = get();
      const b = shapeBounds(shape.corners);
      const corners =
        kind === "l"
          ? lShape(shape)
          : rectangleShape(b.x1 - b.x0, b.y1 - b.y0, shape.height).corners.map((p) => ({ x: cm(p.x + b.x0), y: cm(p.y + b.y0) }));
      reshape({ corners, height: shape.height, slopes: [] }, { walls: corners.map(() => null), selectedWall: 0 });
    },
    moveCorner: (index, to) => {
      const { shape } = get();
      const corners = shape.corners.map((p, i) => (i === index ? snapCorner(shape.corners, index, to) : p));
      return reshape({ ...shape, corners });
    },
    splitWall: (wall, at = 0.5) => {
      const { shape, walls } = get();
      const c = shape.corners;
      if (c.length >= SHAPE_LIMITS.corners.max) return;
      const a = c[wall]!;
      const b = c[(wall + 1) % c.length]!;
      const t = Math.min(0.9, Math.max(0.1, at));
      // Ívelt falon az új sarok az ív pontja, és a két fele ugyanolyan sugarú marad
      const pts = wallPoints(shape, wall);
      const on = pts.length > 2 ? pts[Math.round(t * (pts.length - 1))]! : { x: a.x + (b.x - a.x) * t, y: a.y + (b.y - a.y) * t };
      const mid = { x: cm(on.x), y: cm(on.y) };
      const arcs = (shape.arcs ?? []).flatMap((s) =>
        s.wall < wall ? [s] : s.wall > wall ? [{ ...s, wall: s.wall + 1 }] : [s, { ...s, wall: wall + 1 }]
      );
      const slopes = shape.slopes.flatMap((s) =>
        s.wall < wall ? [s] : s.wall > wall ? [{ ...s, wall: s.wall + 1 }] : [s, { ...s, wall: wall + 1 }]
      );
      reshape(
        { ...shape, corners: [...c.slice(0, wall + 1), mid, ...c.slice(wall + 1)], slopes, arcs },
        { walls: [...walls.slice(0, wall + 1), walls[wall] ?? null, ...walls.slice(wall + 1)], selectedWall: wall }
      );
    },
    removeCorner: (index) => {
      const { shape, walls } = get();
      const n = shape.corners.length;
      if (n <= SHAPE_LIMITS.corners.min) return;
      // A sarok két fala közül az előző marad meg; az első saroknál az utolsó fal
      const gone = index;
      const slopes = shape.slopes.filter((s) => s.wall !== gone).map((s) => (s.wall > gone ? { ...s, wall: s.wall - 1 } : s));
      reshape(
        {
          ...shape,
          corners: shape.corners.filter((_, i) => i !== index),
          slopes,
          arcs: (shape.arcs ?? []).filter((s) => s.wall !== gone).map((s) => (s.wall > gone ? { ...s, wall: s.wall - 1 } : s)),
        },
        { walls: walls.filter((_, i) => i !== gone), selectedWall: Math.max(0, Math.min(n - 2, index - 1)) }
      );
    },
    setWallLength: (wall, length) => {
      const { shape } = get();
      const c = shape.corners;
      const n = c.length;
      const a = c[wall]!;
      const end = (wall + 1) % n;
      const b = c[end]!;
      const len = Math.hypot(b.x - a.x, b.y - a.y);
      const ux = (b.x - a.x) / len;
      const uy = (b.y - a.y) / len;
      const d = length - len;
      const after = (wall + 2) % n;
      const q = c[after]!;
      const square = n > 3 && Math.abs((q.x - b.x) * ux + (q.y - b.y) * uy) < 0.02;
      const shift = (p: RoomCorner) => ({ x: cm(p.x + ux * d), y: cm(p.y + uy * d) });
      return reshape({ ...shape, corners: c.map((p, i) => (i === end || (square && i === after) ? shift(p) : p)) });
    },
    setWallAngle: (wall, degrees) => {
      const { shape } = get();
      const c = shape.corners;
      const n = c.length;
      const b = c[(wall + 1) % n]!;
      const after = (wall + 2) % n;
      const q = c[after]!;
      // A szög a körbejárás irányától független; próbával döntjük el, merre kell fordulni
      const turn = ((degrees - wallAngle(c, wall)) * Math.PI) / 180;
      const spin = (f: number) => ({
        x: cm(b.x + (q.x - b.x) * Math.cos(f) - (q.y - b.y) * Math.sin(f)),
        y: cm(b.y + (q.x - b.x) * Math.sin(f) + (q.y - b.y) * Math.cos(f)),
      });
      for (const f of [-turn, turn]) {
        const corners = c.map((p, i) => (i === after ? spin(f) : p));
        const off = Math.abs(wallAngle(corners, wall) - degrees);
        if (Math.min(off, 360 - off) < 2) return reshape({ ...shape, corners });
      }
      return false;
    },
    setArc: (wall, patch) => {
      const { shape } = get();
      const rest = (shape.arcs ?? []).filter((s) => s.wall !== wall);
      if (patch === null) return reshape({ ...shape, arcs: rest });
      const c = shape.corners;
      const a = c[wall]!;
      const b = c[(wall + 1) % c.length]!;
      const len = Math.hypot(b.x - a.x, b.y - a.y);
      const now = shape.arcs?.find((s) => s.wall === wall) ?? { wall, radius: len, out: true };
      const next = { ...now, ...patch, wall };
      next.radius = Math.min(Math.max(next.radius, Math.ceil(len * 50) / 100), SHAPE_LIMITS.radius.max);
      return reshape({ ...shape, arcs: [...rest, next].sort((x, y) => x.wall - y.wall) });
    },
    setSlope: (wall, patch) => {
      const { shape } = get();
      const rest = shape.slopes.filter((s) => s.wall !== wall);
      if (patch === null) {
        reshape({ ...shape, slopes: rest });
        return;
      }
      const now = shape.slopes.find((s) => s.wall === wall) ?? { wall, low: Math.min(NEW_SLOPE.low, cm(shape.height - 0.3)), width: NEW_SLOPE.width };
      const next = { ...now, ...patch, wall };
      next.low = cm(Math.min(Math.max(next.low, 0), shape.height - 0.05));
      next.width = cm(Math.min(Math.max(next.width, SHAPE_LIMITS.slopeWidth.min), SHAPE_LIMITS.slopeWidth.max));
      reshape({ ...shape, slopes: [...rest, next].sort((x, y) => x.wall - y.wall) });
    },
    setWallMaterial: (wall, material) => update({ walls: get().walls.map((m, i) => (i === wall ? material : m)) }),
    setMaterial: (which, material) => update({ [which]: material }),
    movePlace: (place, to) => {
      const { shape, places } = get();
      update({ places: { ...places, [place]: keepInside(shape, to) } });
    },
    addFurniture: (kind) => {
      const { shape, furniture } = get();
      if (furniture.length >= MAX_FURNITURE) return;
      const b = shapeBounds(shape.corners);
      const p = keepInside(shape, { x: (b.x0 + b.x1) / 2, y: (b.y0 + b.y1) / 2, z: 0 }, 0.3);
      const width = FURNITURE[kind].width ? { width: FURNITURE[kind].size[0] } : {};
      update({ furniture: [...furniture, { kind, x: p.x, y: p.y, turn: 0, ...width }], selectedFurniture: furniture.length });
    },
    updateFurniture: (index, patch) => {
      const { shape, furniture } = get();
      update({
        furniture: furniture.map((f, i) => {
          if (i !== index) return f;
          const next = { ...f, ...patch };
          const p = keepInside(shape, { x: next.x, y: next.y, z: 0 });
          return { ...next, x: p.x, y: p.y, turn: ((Math.round(next.turn / 15) * 15) % 360 + 360) % 360 };
        }),
      });
    },
    removeFurniture: (index) => update({ furniture: get().furniture.filter((_, i) => i !== index), selectedFurniture: null }),
    setChannel: (channel) => update({ channel }),
  };
});
