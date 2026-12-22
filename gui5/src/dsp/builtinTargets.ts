/**
 * Beépített célgörbék (J4b): szoba/hangfal (a motor `buildTargetCurve` képletének TS-másolata)
 * és saját, egyszerűsített fejhallgató/fülhallgató célok (`buildCompositeTarget`-tel, alapgörbe nélkül).
 *
 * Harmadik féltől származó görbeadat nem szerepel itt: a kutatási célok (AutoEq) csak kattintásra tölthetők le.
 */
import {
  buildCompositeTarget,
  type CompositeTargetOptions,
} from "@/dsp/headphoneTarget";
import { TARGET_EVAL_RATE, targetGrid, type TargetKind } from "@/dsp/targetLibrary";

/** A motor által elfogadott szobacél-modellek (`include/room/measurement_manager.hpp:101-139`). */
export type RoomTargetModel = "flat" | "room_balanced" | "room_warm";

export interface RoomTargetParams {
  model: RoomTargetModel;
  /** Mélykiemelés 20 Hz-en (−6…10 dB). */
  bassDb: number;
  /** Magasesés 20 kHz-en (−6…3 dB). */
  trebleDb: number;
  /** Mély töréspont (60…250 Hz). */
  kneeHz: number;
}

export const ROOM_TARGET_LIMITS = {
  bassMin: -6,
  bassMax: 10,
  trebleMin: -6,
  trebleMax: 3,
  kneeMin: 60,
  kneeMax: 250,
} as const;

export type BuiltinRoomTargetId =
  | "room_flat"
  | "room_balanced"
  | "room_warm"
  | "room_gentle"
  | "room_slope"
  | "room_bass_slope";

export type BuiltinHpTargetId =
  | "hp_neutral"
  | "hp_neutral_bass"
  | "hp_neutral_warm"
  | "iem_neutral"
  | "iem_neutral_bass";

export type BuiltinTargetId = BuiltinRoomTargetId | BuiltinHpTargetId;

export interface BuiltinRoomTargetDef {
  id: BuiltinRoomTargetId;
  kind: "room";
  labelKey: string;
  roomParams: RoomTargetParams;
}

export interface BuiltinHpTargetDef {
  id: BuiltinHpTargetId;
  kind: "headphone" | "iem";
  labelKey: string;
  /** Saját, egyszerűsített közelítés (nem kutatási cél). */
  isApproximation: true;
  composite: Partial<CompositeTargetOptions>;
}

export type BuiltinTargetDef = BuiltinRoomTargetDef | BuiltinHpTargetDef;

function clamp(v: number, lo: number, hi: number): number {
  return Math.min(hi, Math.max(lo, v));
}

const LOG20 = Math.log10(20);
const LOG1K = Math.log10(1000);
const LOG20K = Math.log10(20000);

/**
 * Egyetlen frekvenciapont értéke a motor szobacél-képletével.
 * Forrás: `include/room/measurement_manager.hpp:101-139` (`buildTargetCurve`).
 */
export function evalRoomTargetAt(freqHz: number, params: RoomTargetParams): number {
  if (params.model === "flat") return 0;
  const bassDb = clamp(params.bassDb, ROOM_TARGET_LIMITS.bassMin, ROOM_TARGET_LIMITS.bassMax);
  const trebleDb = clamp(params.trebleDb, ROOM_TARGET_LIMITS.trebleMin, ROOM_TARGET_LIMITS.trebleMax);
  const kneeHz = clamp(params.kneeHz, ROOM_TARGET_LIMITS.kneeMin, ROOM_TARGET_LIMITS.kneeMax);

  if (freqHz <= 20) return bassDb;
  if (freqHz < kneeHz) {
    const logKnee = Math.log10(kneeHz);
    const ratio = (logKnee - Math.log10(freqHz)) / Math.max(1e-6, logKnee - LOG20);
    return bassDb * ratio;
  }
  if (freqHz <= 1000) return 0;
  const ratio = Math.min(1, (Math.log10(freqHz) - LOG1K) / (LOG20K - LOG1K));
  return trebleDb * ratio;
}

/** A motor szobacél-képletének kiértékelése tetszőleges frekvenciarácson. */
export function evalRoomTargetCurve(grid: readonly number[], params: RoomTargetParams): number[] {
  return grid.map((f) => evalRoomTargetAt(f, params));
}

/** A 6 beépített szobacél (mindegyik a motor paraméterhatárain belül van, így átadható a szobakorrekciónak). */
export const BUILTIN_ROOM_TARGETS: readonly BuiltinRoomTargetDef[] = [
  {
    id: "room_flat",
    kind: "room",
    labelKey: "eqTarget.builtin.roomFlat",
    roomParams: { model: "flat", bassDb: 0, trebleDb: 0, kneeHz: 160 },
  },
  {
    id: "room_balanced",
    kind: "room",
    labelKey: "eqTarget.builtin.roomBalanced",
    roomParams: { model: "room_balanced", bassDb: 4, trebleDb: -3, kneeHz: 160 },
  },
  {
    id: "room_warm",
    kind: "room",
    labelKey: "eqTarget.builtin.roomWarm",
    roomParams: { model: "room_warm", bassDb: 6, trebleDb: -3, kneeHz: 160 },
  },
  {
    id: "room_gentle",
    kind: "room",
    labelKey: "eqTarget.builtin.roomGentle",
    roomParams: { model: "room_balanced", bassDb: 2, trebleDb: -2, kneeHz: 120 },
  },
  {
    id: "room_slope",
    kind: "room",
    labelKey: "eqTarget.builtin.roomSlope",
    roomParams: { model: "room_balanced", bassDb: 3, trebleDb: -4.5, kneeHz: 250 },
  },
  {
    id: "room_bass_slope",
    kind: "room",
    labelKey: "eqTarget.builtin.roomBassSlope",
    roomParams: { model: "room_balanced", bassDb: 8, trebleDb: -4, kneeHz: 120 },
  },
];

const HP_EAR_PEAK = { freqHz: 2700, gainDb: 11, q: 0.9 } as const;
const HP_TREBLE_SHELF = { freqHz: 10000, gainDb: -4, q: 0.7 } as const;
const IEM_EAR_PEAK = { freqHz: 2900, gainDb: 13, q: 1.0 } as const;
const IEM_TREBLE_SHELF = { freqHz: 10000, gainDb: -6, q: 0.7 } as const;

/** Az 5 beépített, offline fejhallgató- és fülhallgató-cél (saját, egyszerűsített közelítések). */
export const BUILTIN_HP_TARGETS: readonly BuiltinHpTargetDef[] = [
  {
    id: "hp_neutral",
    kind: "headphone",
    labelKey: "eqTarget.builtin.hpNeutral",
    isApproximation: true,
    composite: {
      tiltDbPerOct: 0,
      tiltRefHz: 1000,
      bassShelf: { freqHz: 105, gainDb: 0, q: 0.7 },
      trebleShelf: { ...HP_TREBLE_SHELF },
      peaks: [{ ...HP_EAR_PEAK }],
      sampleRate: TARGET_EVAL_RATE,
    },
  },
  {
    id: "hp_neutral_bass",
    kind: "headphone",
    labelKey: "eqTarget.builtin.hpNeutralBass",
    isApproximation: true,
    composite: {
      tiltDbPerOct: 0,
      tiltRefHz: 1000,
      bassShelf: { freqHz: 105, gainDb: 6, q: 0.7 },
      trebleShelf: { ...HP_TREBLE_SHELF },
      peaks: [{ ...HP_EAR_PEAK }],
      sampleRate: TARGET_EVAL_RATE,
    },
  },
  {
    id: "hp_neutral_warm",
    kind: "headphone",
    labelKey: "eqTarget.builtin.hpNeutralWarm",
    isApproximation: true,
    composite: {
      tiltDbPerOct: -0.8,
      tiltRefHz: 1000,
      bassShelf: { freqHz: 105, gainDb: 0, q: 0.7 },
      trebleShelf: { ...HP_TREBLE_SHELF },
      peaks: [{ ...HP_EAR_PEAK }],
      sampleRate: TARGET_EVAL_RATE,
    },
  },
  {
    id: "iem_neutral",
    kind: "iem",
    labelKey: "eqTarget.builtin.iemNeutral",
    isApproximation: true,
    composite: {
      tiltDbPerOct: 0,
      tiltRefHz: 1000,
      bassShelf: { freqHz: 105, gainDb: 0, q: 0.7 },
      trebleShelf: { ...IEM_TREBLE_SHELF },
      peaks: [{ ...IEM_EAR_PEAK }],
      sampleRate: TARGET_EVAL_RATE,
    },
  },
  {
    id: "iem_neutral_bass",
    kind: "iem",
    labelKey: "eqTarget.builtin.iemNeutralBass",
    isApproximation: true,
    composite: {
      tiltDbPerOct: 0,
      tiltRefHz: 1000,
      bassShelf: { freqHz: 105, gainDb: 8, q: 0.7 },
      trebleShelf: { ...IEM_TREBLE_SHELF },
      peaks: [{ ...IEM_EAR_PEAK }],
      sampleRate: TARGET_EVAL_RATE,
    },
  },
];

export const BUILTIN_TARGETS: readonly BuiltinTargetDef[] = [
  ...BUILTIN_ROOM_TARGETS,
  ...BUILTIN_HP_TARGETS,
];

const BUILTIN_BY_ID = new Map<string, BuiltinTargetDef>(BUILTIN_TARGETS.map((d) => [d.id, d]));

export function getBuiltinTarget(id: string): BuiltinTargetDef | undefined {
  return BUILTIN_BY_ID.get(id);
}

export function isBuiltinRoomTarget(def: BuiltinTargetDef | undefined): def is BuiltinRoomTargetDef {
  return Boolean(def && def.kind === "room");
}

export function builtinTargetsByKind(kind: TargetKind): BuiltinTargetDef[] {
  return BUILTIN_TARGETS.filter((d) => d.kind === kind);
}

/** Egy beépített cél kiértékelése a megadott rácson (nyers, normalizálás előtti értékek). */
export function evaluateBuiltinTarget(
  def: BuiltinTargetDef,
  grid: readonly number[] = targetGrid()
): number[] {
  if (def.kind === "room") {
    return evalRoomTargetCurve(grid, def.roomParams);
  }
  return buildCompositeTarget(grid, null, def.composite);
}

/** Megvizsgálja, hogy a megadott motor-szobacél paraméterek egyeznek-e egy beépített szobacéllal. */
export function roomParamsMatch(
  a: RoomTargetParams,
  b: { target: RoomTargetModel | "room_preserve"; bassDb: number; trebleDb: number; kneeHz: number }
): boolean {
  if (a.model === "flat" && b.target === "flat") return true;
  if (a.model !== b.target) return false;
  return (
    Math.abs(a.bassDb - b.bassDb) < 0.05 &&
    Math.abs(a.trebleDb - b.trebleDb) < 0.05 &&
    Math.abs(a.kneeHz - b.kneeHz) < 0.5
  );
}
