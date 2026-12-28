import { create } from "zustand";
import {
  clampToRoom,
  ROOM_LIMITS,
  type RoomLayout,
  type RoomPlace,
  type RoomPoint,
  type RoomSize,
} from "@/dsp/roomModes";
import type { AbsorberMaterial } from "@/dsp/porousAbsorber";
import { FIELD_F_MAX, FIELD_F_MIN } from "@/dsp/roomField";
import { MAX_OPENINGS, OPENING_MIN, wallLength, type RoomOpening, type RoomWall } from "@/dsp/roomOpening";

/** A felülnézet hullámtérképe: kikapcsolva, szint (dB) vagy a hullám mozgása. */
export type RoomPlanMap = "off" | "level" | "wave";

export const ROOM_PLAN_STORAGE_KEY = "aqulify_room_plan";

/** A panel adatai a „Panelhelyek” sávján; a választás megmarad (külön kulcson, a rajz mentése nem változik). */
export const ROOM_PANEL_STORAGE_KEY = "aqulify_room_panel";
export const PANEL_MATERIALS: readonly AbsorberMaterial[] = ["rockwool", "glasswool", "foam"];
export const PANEL_THICKNESS_CM = [5, 10, 15] as const;
export const PANEL_GAP_CM = [0, 5, 10] as const;

export interface RoomPanelSpec {
  material: AbsorberMaterial;
  thicknessCm: (typeof PANEL_THICKNESS_CM)[number];
  gapCm: (typeof PANEL_GAP_CM)[number];
}

export const DEFAULT_ROOM_PANEL: RoomPanelSpec = { material: "rockwool", thicknessCm: 10, gapCm: 0 };

/** A tárolt panel; a hibás vagy ismeretlen mező az alapértéket kapja. */
export function readRoomPanel(): RoomPanelSpec {
  const d = DEFAULT_ROOM_PANEL;
  try {
    const o: unknown = JSON.parse(localStorage.getItem(ROOM_PANEL_STORAGE_KEY) ?? "null");
    if (!isObj(o)) return d;
    return {
      material: PANEL_MATERIALS.find((m) => m === o.material) ?? d.material,
      thicknessCm: PANEL_THICKNESS_CM.find((v) => v === o.thicknessCm) ?? d.thicknessCm,
      gapCm: PANEL_GAP_CM.find((v) => v === o.gapCm) ?? d.gapCm,
    };
  } catch {
    return d;
  }
}

/** Melyik hangfal szól a számított görbén. */
export type RoomPlanChannel = "left" | "right" | "both";

/**
 * Egy hely úgy, ahogy a felhasználó letette. A vízszintes hely a középvonaltól mért távolság (jobbra pozitív), így a
 * szélesség állításakor a hangfalak és a hallgató a középvonalhoz képest maradnak.
 */
export interface PlanSpot {
  dx: number;
  y: number;
  z: number;
}

export interface RoomPlan {
  room: RoomSize;
  spots: Record<RoomPlace, PlanSpot>;
  /** A két hangfal tükrösen, együtt mozog. */
  mirror: boolean;
  channel: RoomPlanChannel;
  /** A nyílások úgy, ahogy a felhasználó megadta; az érvényes alak: `planOpenings`. */
  openings: RoomOpening[];
}

/** A „Sarokba” gomb ennyire teszi a hangfal közepét a két faltól (m). */
export const CORNER_DISTANCE = 0.45;
/** Ha mindkét hangfal ugyanahhoz a sarokhoz kerül, legalább ennyire állnak egymástól (m). */
export const SAME_CORNER_MIN_GAP = 0.6;
/** A nyomástérkép kezdő frekvenciája (Hz). */
export const DEFAULT_MAP_FREQ = 60;

/** Az új nyílás szélessége (m). */
const NEW_OPENING_WIDTH = 2;

export const DEFAULT_ROOM_PLAN: RoomPlan = {
  room: { width: 4, depth: 5, height: 2.6 },
  spots: {
    left: { dx: -1, y: 0.7, z: 0.9 },
    right: { dx: 1, y: 0.7, z: 0.9 },
    listener: { dx: 0, y: 3.2, z: 1.1 },
  },
  mirror: true,
  channel: "both",
  openings: [],
};

/** Egész centiméter: a húzás és a léptetés ne hagyjon hosszú törtet. */
const cm = (v: number) => Math.round(v * 100) / 100;

/**
 * Az érvényes elrendezés: a kisebbre állított szobából kilógó hely a falnál áll. A letett hely nem vész el, ezért ha a
 * szoba újra nagyobb (például a méret gépelése közben), minden visszakerül oda, ahol volt.
 */
export function planLayout(plan: Pick<RoomPlan, "room" | "spots">): RoomLayout {
  const { room, spots } = plan;
  const at = (s: PlanSpot): RoomPoint => {
    const p = clampToRoom(room, { x: room.width / 2 + s.dx, y: s.y, z: s.z });
    return { x: cm(p.x), y: cm(p.y), z: cm(p.z) };
  };
  return { room, left: at(spots.left), right: at(spots.right), listener: at(spots.listener) };
}

/**
 * Az érvényes nyílások: a szoba kicsinyítésekor a falra és a mennyezet alá szorítva. A megadott érték itt sem vész el.
 */
export function planOpenings({ room, openings }: Pick<RoomPlan, "room" | "openings">): RoomOpening[] {
  return openings.map((o) => {
    const len = wallLength(room, o.wall);
    const width = Math.min(Math.max(o.width, OPENING_MIN.width), len);
    return {
      wall: o.wall,
      width: cm(width),
      start: cm(Math.min(Math.max(o.start, 0), len - width)),
      height: cm(Math.min(Math.max(o.height, OPENING_MIN.height), room.height)),
    };
  });
}

/**
 * A szoba térfogata (m³), ha a felhasználó beállította a méreteket. Az alapméret nem valódi adat, ezért arra `null`.
 */
export function planVolume(room: RoomSize): number | null {
  const d = DEFAULT_ROOM_PLAN.room;
  if (room.width === d.width && room.depth === d.depth && room.height === d.height) return null;
  return room.width * room.depth * room.height;
}

const isObj = (v: unknown): v is Record<string, unknown> => typeof v === "object" && v !== null;
const within = (v: unknown, min: number, max: number): v is number => typeof v === "number" && v >= min && v <= max;

const WALLS: readonly RoomWall[] = ["right", "left", "back", "front"];

/** A tárolt nyílások. A 7c előtti mentésben nincs ilyen mező; a hibás bejegyzés kimarad, a rajz többi része marad. */
function readOpenings(v: unknown): RoomOpening[] {
  if (!Array.isArray(v)) return [];
  const max = ROOM_LIMITS.width.max;
  const out: RoomOpening[] = [];
  for (const o of v as unknown[]) {
    if (!isObj(o)) continue;
    const wall = WALLS.find((w) => w === o.wall);
    const { start, width, height } = o;
    if (!wall || !within(start, 0, max) || !within(width, OPENING_MIN.width, max)) continue;
    if (!within(height, OPENING_MIN.height, ROOM_LIMITS.height.max)) continue;
    out.push({ wall, start, width, height });
  }
  return out.slice(0, MAX_OPENINGS);
}

/** A tárolt rajz; ha bármelyik mérete vagy helye hibás, az egész rajz alapra áll, hogy ne keveredjen a két állapot. */
export function readRoomPlan(): RoomPlan {
  try {
    const o: unknown = JSON.parse(localStorage.getItem(ROOM_PLAN_STORAGE_KEY) ?? "null");
    if (!isObj(o) || !isObj(o.room) || !isObj(o.spots)) return DEFAULT_ROOM_PLAN;
    const { width, depth, height } = o.room;
    const L = ROOM_LIMITS;
    if (!within(width, L.width.min, L.width.max)) return DEFAULT_ROOM_PLAN;
    if (!within(depth, L.depth.min, L.depth.max)) return DEFAULT_ROOM_PLAN;
    if (!within(height, L.height.min, L.height.max)) return DEFAULT_ROOM_PLAN;
    const spots = {} as Record<RoomPlace, PlanSpot>;
    for (const place of ["left", "right", "listener"] as const) {
      const s = o.spots[place];
      if (!isObj(s)) return DEFAULT_ROOM_PLAN;
      const { dx, y, z } = s;
      if (!within(dx, -L.width.max, L.width.max) || !within(y, 0, L.depth.max) || !within(z, 0, L.height.max)) {
        return DEFAULT_ROOM_PLAN;
      }
      spots[place] = { dx, y, z };
    }
    return {
      room: { width, depth, height },
      spots,
      mirror: typeof o.mirror === "boolean" ? o.mirror : DEFAULT_ROOM_PLAN.mirror,
      channel: o.channel === "left" || o.channel === "right" ? o.channel : "both",
      openings: readOpenings(o.openings),
    };
  } catch {
    return DEFAULT_ROOM_PLAN;
  }
}

interface RoomPlanState extends RoomPlan {
  /** Húzás közben igaz: ilyenkor nincs mentés, és a nagy szoba görbéje közelítő. */
  dragging: boolean;
  /** A térkép és a hangja (Hz) nem mentődik: induláskor mindig ki van kapcsolva. */
  map: RoomPlanMap;
  mapFreq: number;
  /** Panelhelyek a rajzon. Nem mentődik, alapból ki van kapcsolva; a térképpel egyszerre csak az egyik látszik. */
  panels: boolean;
  panel: RoomPanelSpec;
  setPanels: (on: boolean) => void;
  setPanel: (patch: Partial<RoomPanelSpec>) => void;
  setMap: (map: RoomPlanMap) => void;
  /** A térkép sávjára szorítva, fél hertzre kerekítve. */
  setMapFreq: (freq: number) => void;
  setSize: (field: keyof RoomSize, value: number) => void;
  /** Hely letétele (m, a falaktól); a szobán kívüli pont a falnál áll meg. */
  movePlace: (place: RoomPlace, to: RoomPoint) => void;
  setMirror: (on: boolean) => void;
  setChannel: (channel: RoomPlanChannel) => void;
  setDragging: (on: boolean) => void;
  /** Új nyílás a jobb, vagy ha ott már van, a következő szabad fal közepén, teljes magasságban. */
  addOpening: () => void;
  updateOpening: (index: number, patch: Partial<RoomOpening>) => void;
  removeOpening: (index: number) => void;
  /** A két hangfal tükrösen az elülső sarkokba, `CORNER_DISTANCE`-ra a két faltól; a magasságuk marad. */
  placeInCorners: () => void;
  /**
   * Mindkét hangfal ugyanahhoz az elülső sarokhoz (P7, 2026-12-24): a külső hangfal `CORNER_DISTANCE`-ra kerül a két
   * faltól, a másik mellé az elülső fal mentén, a mostani távolságukat megtartva (legalább `SAME_CORNER_MIN_GAP`,
   * legfeljebb addig, hogy a belső hangfal a középvonalig érjen). A magasságuk marad. Tükrösen ez nem lehetséges,
   * ezért a tükrös mozgatás kikapcsol.
   */
  placeInCorner: (side: "left" | "right") => void;
}

const mirrored = (s: PlanSpot): PlanSpot => ({ ...s, dx: -s.dx });

export const useRoomPlanStore = create<RoomPlanState>((set, get) => {
  const save = () => {
    const { room, spots, mirror, channel, openings, dragging } = get();
    if (dragging) return;
    try {
      localStorage.setItem(ROOM_PLAN_STORAGE_KEY, JSON.stringify({ room, spots, mirror, channel, openings }));
    } catch {
      // Figyelmen kívül hagyható (privát ablak, tiltott tár)
    }
  };
  const update = (patch: Partial<RoomPlanState>) => {
    set(patch);
    save();
  };
  return {
    ...readRoomPlan(),
    dragging: false,
    map: "off",
    mapFreq: DEFAULT_MAP_FREQ,
    panels: false,
    panel: readRoomPanel(),
    setPanels: (panels) => set(panels ? { panels, map: "off" } : { panels }),
    setPanel: (patch) => {
      const panel = { ...get().panel, ...patch };
      set({ panel });
      try {
        localStorage.setItem(ROOM_PANEL_STORAGE_KEY, JSON.stringify(panel));
      } catch {
        // Figyelmen kívül hagyható (privát ablak, tiltott tár)
      }
    },
    setMap: (map) => set(map === "off" ? { map } : { map, panels: false }),
    setMapFreq: (f) => set({ mapFreq: Math.round(Math.min(Math.max(f, FIELD_F_MIN), FIELD_F_MAX) * 2) / 2 }),
    setSize: (field, value) => update({ room: { ...get().room, [field]: value } }),
    movePlace: (place, to) => {
      const { room, spots, mirror } = get();
      const p = clampToRoom(room, to);
      const spot: PlanSpot = { dx: p.x - room.width / 2, y: p.y, z: p.z };
      const next = { ...spots, [place]: spot };
      if (mirror && place === "left") next.right = mirrored(spot);
      if (mirror && place === "right") next.left = mirrored(spot);
      update({ spots: next });
    },
    setMirror: (mirror) => {
      const { spots } = get();
      update(mirror ? { mirror, spots: { ...spots, right: mirrored(spots.left) } } : { mirror });
    },
    setChannel: (channel) => update({ channel }),
    setDragging: (dragging) => update({ dragging }),
    addOpening: () => {
      const { room, openings } = get();
      if (openings.length >= MAX_OPENINGS) return;
      const wall = WALLS.find((w) => !openings.some((o) => o.wall === w))!;
      const len = wallLength(room, wall);
      const width = Math.min(NEW_OPENING_WIDTH, len);
      const opening: RoomOpening = { wall, width, start: cm((len - width) / 2), height: ROOM_LIMITS.height.max };
      update({ openings: [...openings, opening] });
    },
    updateOpening: (index, patch) =>
      update({ openings: get().openings.map((o, i) => (i === index ? { ...o, ...patch } : o)) }),
    removeOpening: (index) => update({ openings: get().openings.filter((_, i) => i !== index) }),
    placeInCorners: () => {
      const { room, spots } = get();
      const dx = room.width / 2 - CORNER_DISTANCE;
      const at = (s: PlanSpot, x: number): PlanSpot => ({ dx: x, y: CORNER_DISTANCE, z: s.z });
      update({ spots: { ...spots, left: at(spots.left, -dx), right: at(spots.right, dx) } });
    },
    placeInCorner: (side) => {
      const { room, spots } = get();
      const now = planLayout({ room, spots });
      const most = Math.max(SAME_CORNER_MIN_GAP, room.width / 2 - CORNER_DISTANCE);
      const gap = cm(Math.min(Math.max(Math.abs(now.right.x - now.left.x), SAME_CORNER_MIN_GAP), most));
      // a bal hangfal a bal oldalon marad: a bal sarokban ő a külső, a jobb sarokban a jobb hangfal
      const leftX = side === "left" ? CORNER_DISTANCE : room.width - CORNER_DISTANCE - gap;
      const at = (s: PlanSpot, x: number): PlanSpot => ({ dx: cm(x - room.width / 2), y: CORNER_DISTANCE, z: s.z });
      update({ mirror: false, spots: { ...spots, left: at(spots.left, leftX), right: at(spots.right, leftX + gap) } });
    },
  };
});
