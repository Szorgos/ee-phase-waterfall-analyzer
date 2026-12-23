import { create } from "zustand";
import {
  clampToRoom,
  ROOM_LIMITS,
  type RoomLayout,
  type RoomPlace,
  type RoomPoint,
  type RoomSize,
} from "@/dsp/roomModes";

export const ROOM_PLAN_STORAGE_KEY = "aqulify_room_plan";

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
}

export const DEFAULT_ROOM_PLAN: RoomPlan = {
  room: { width: 4, depth: 5, height: 2.6 },
  spots: {
    left: { dx: -1, y: 0.7, z: 0.9 },
    right: { dx: 1, y: 0.7, z: 0.9 },
    listener: { dx: 0, y: 3.2, z: 1.1 },
  },
  mirror: true,
  channel: "both",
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

const isObj = (v: unknown): v is Record<string, unknown> => typeof v === "object" && v !== null;
const within = (v: unknown, min: number, max: number): v is number => typeof v === "number" && v >= min && v <= max;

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
    };
  } catch {
    return DEFAULT_ROOM_PLAN;
  }
}

interface RoomPlanState extends RoomPlan {
  /** Húzás közben igaz: ilyenkor nincs mentés, és a nagy szoba görbéje közelítő. */
  dragging: boolean;
  setSize: (field: keyof RoomSize, value: number) => void;
  /** Hely letétele (m, a falaktól); a szobán kívüli pont a falnál áll meg. */
  movePlace: (place: RoomPlace, to: RoomPoint) => void;
  setMirror: (on: boolean) => void;
  setChannel: (channel: RoomPlanChannel) => void;
  setDragging: (on: boolean) => void;
}

const mirrored = (s: PlanSpot): PlanSpot => ({ ...s, dx: -s.dx });

export const useRoomPlanStore = create<RoomPlanState>((set, get) => {
  const save = () => {
    const { room, spots, mirror, channel, dragging } = get();
    if (dragging) return;
    try {
      localStorage.setItem(ROOM_PLAN_STORAGE_KEY, JSON.stringify({ room, spots, mirror, channel }));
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
  };
});
