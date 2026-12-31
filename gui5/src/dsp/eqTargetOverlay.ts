/**
 * Az EQ-vászon célsávjának közös kiértékelése (React és körkörös store-import nélkül).
 * Ezt használja a rajzolás (`EqSpectrumCanvas`) és a J1 skálaigazítás (`dspStore.fitEqView`) is,
 * hogy a látható sávok és a várható görbe pontosan ugyanazon a képleten számolódjanak.
 */
import {
  evaluateBuiltinTarget,
  getBuiltinTarget,
  isBuiltinRoomTarget,
  roomParamsMatch,
  type BuiltinRoomTargetDef,
  type RoomTargetModel,
} from "@/dsp/builtinTargets";
import { autoEqTargetKind } from "@/dsp/rigMap";
import { interpolateLogF, makeLogGrid, smoothVariableOctave, type FrCurve } from "@/dsp/headphoneTarget";
import {
  buildTargetBand,
  computeExpectedCurve,
  resolveNormMode,
  targetOverlayExtent,
  yAxisLabelKeyForNorm,
  type ResolvedNormMode,
  type TargetBandCurve,
  type TargetNormOption,
  type TolerancePreset,
} from "@/dsp/targetBand";
import {
  evaluateTarget,
  targetGrid,
  targetKindFromMeta,
  type TargetCurveDoc,
  type TargetKind,
} from "@/dsp/targetLibrary";
import type { EqBandPayload, MeasurementResultMessage } from "@/ws/protocol";

export const MAX_TARGET_BANDS = 3;

export interface RoomMeasurementSnapshot {
  result: MeasurementResultMessage | null;
  /** A „room_preserve” a mérésből készül, ezért nincs beépített, képlettel leírt párja. */
  target: RoomTargetModel | "room_preserve";
  bassDb: number;
  trebleDb: number;
  kneeHz: number;
}

/** A `toolsStore` által regisztrált olvasó (így nincs körkörös import a `dspStore` és a `toolsStore` között). */
let roomReader: (() => RoomMeasurementSnapshot) | null = null;

export function registerRoomMeasurementReader(reader: () => RoomMeasurementSnapshot): void {
  roomReader = reader;
}

export function readRoomMeasurementSnapshot(): RoomMeasurementSnapshot | null {
  return roomReader ? roomReader() : null;
}

export interface ResolvedTargetBand extends TargetBandCurve {
  id: string;
  slot: 0 | 1 | 2;
  kind: TargetKind;
  active: boolean;
  /** Ha a cél beépített szobacél, itt a definíciója (a „Használat a szobakorrekció céljaként” gombhoz). */
  builtinRoom: BuiltinRoomTargetDef | null;
  /** Ha a cél saját egyszerűsített fejhallgató/IEM közelítés. */
  isApproximation: boolean;
  /** Ha a cél letöltött AutoEq kutatási görbe. */
  isAutoEq: boolean;
}

export interface EqTargetOverlayResult {
  /** Legfeljebb 3 kirajzolható célsáv. */
  bands: ResolvedTargetBand[];
  /** Az aktív sáv (ha van legalább 1). */
  activeBand: ResolvedTargetBand | null;
  /** „expected” = (a) mérés mellett (várható görbe + kilépés); „guide” = (b) mérés nélkül; „none” = nincs cél. */
  mode: "none" | "guide" | "expected";
  /** Milyen mérés aktív az (a) módban. */
  measurementSource: "none" | "room" | "headphone";
  /** A ténylegesen használt normalizálás. */
  resolvedNorm: ResolvedNormMode;
  /** A függőleges tengely feliratának i18n-kulcsa. */
  yAxisLabelKey: string;
  /** Az (a) mód várható görbéje (`V = M + EQ`, normalizálva). */
  expected: {
    freq: number[];
    measuredNormDb: number[];
    expectedDb: number[];
    /** Mért mínusz cél; csak fejhallgató-mérésnél, ha van aktív cél. */
    diffDb: number[] | null;
  } | null;
  /** Mi adja a várható görbe korrekcióját: az EQ sávjai, vagy a betöltött konvolúciós szűrő (számított). */
  expectedSource: "eq" | "filter";
}

export interface ComputeEqTargetOverlayInput {
  slots: readonly (string | null)[];
  activeSlot: number;
  tolerance: TolerancePreset;
  norm: TargetNormOption;
  tiltDbPerOct: number;
  libraryItems: readonly TargetCurveDoc[];
  remoteCurves: Readonly<Record<string, FrCurve>>;
  room: RoomMeasurementSnapshot | null;
  ownHpCurve: FrCurve | null;
  activeEqBands: readonly EqBandPayload[];
  eqSplit: boolean;
  eqActiveChannel: "L" | "R";
  eqEnabled: boolean;
  sampleRate: number;
  /**
   * G3e: a Convolver szűrőjének nagyságmenete a kért rácson (a szűrőfájl mintáiból számítva). Ha meg van adva és ad
   * görbét, a várható görbe `mért + szűrő`; az EQ ilyenkor nem szól (az Equalizer és a Convolver kizárja egymást).
   */
  filterResponse?: ((grid: readonly number[]) => FrCurve | null) | null;
  /** Cél nélkül (nincs kiválasztva, vagy nincs letöltve) is készüljön mért és várható görbe a fejhallgató méréséből. */
  soloMeasurement?: boolean;
  /** Hamis: a fejhallgató mérése simítás nélkül, sűrűbb rácson. */
  smoothed?: boolean;
}

/** A grafikonon bekapcsolt görbék (a kapcsolók a grafikon fölött állnak). */
export interface OverlayVisibility {
  measured: boolean;
  target: boolean;
  expected: boolean;
  diff?: boolean;
}

function targetKindOfId(
  id: string,
  libraryItems: readonly TargetCurveDoc[]
): TargetKind | null {
  if (id.startsWith("builtin:")) {
    const def = getBuiltinTarget(id.slice("builtin:".length));
    return def ? def.kind : null;
  }
  if (id.startsWith("lib:")) {
    const doc = libraryItems.find((d) => d.id === id.slice("lib:".length));
    return doc ? targetKindFromMeta(doc.meta) : null;
  }
  if (id.startsWith("autoeq:")) {
    return autoEqTargetKind(id.slice("autoeq:".length));
  }
  return null;
}

function roomMeasuredCurve(
  result: MeasurementResultMessage,
  eqSplit: boolean,
  ch: "L" | "R"
): FrCurve | null {
  if (!Array.isArray(result.freqs) || result.freqs.length < 2) return null;
  let dbs: number[] | undefined;
  if (eqSplit) {
    dbs = ch === "R" ? result.measured_right_dbs : result.measured_left_dbs;
  }
  if (!Array.isArray(dbs) || dbs.length !== result.freqs.length) {
    dbs = result.measured_dbs;
  }
  if (!Array.isArray(dbs) || dbs.length !== result.freqs.length) return null;
  return { freq: result.freqs, db: dbs };
}

/**
 * Az EQ-vászon célsáv-rétegének teljes kiszámítása a pillanatnyi állapotokból.
 */
export function computeEqTargetOverlay(input: ComputeEqTargetOverlayInput): EqTargetOverlayResult {
  const activeEntries: Array<{ slot: 0 | 1 | 2; id: string; kind: TargetKind }> = [];
  for (let i = 0; i < MAX_TARGET_BANDS; i++) {
    const id = input.slots[i];
    if (!id) continue;
    const kind = targetKindOfId(id, input.libraryItems);
    if (!kind) continue;
    activeEntries.push({ slot: i as 0 | 1 | 2, id, kind });
  }

  const solo = Boolean(input.soloMeasurement && input.ownHpCurve);
  if (activeEntries.length === 0 && !solo) {
    return {
      bands: [],
      activeBand: null,
      mode: "none",
      measurementSource: "none",
      resolvedNorm: "1k",
      yAxisLabelKey: yAxisLabelKeyForNorm("1k", false),
      expected: null,
      expectedSource: "eq",
    };
  }

  // Aktív sáv kiválasztása (ha az activeSlot üres, az első érvényes sáv nyer)
  const chosenEntry =
    activeEntries.find((e) => e.slot === input.activeSlot) ?? activeEntries[0];
  const primaryKind: TargetKind = chosenEntry?.kind ?? "headphone";

  // Mérés forrása a fő (aktív) cél fajtája szerint:
  // szobacélnál a szobamérés, fejhallgató/IEM célnál a saját fejhallgató gyorsítótárazott mérése
  let measurement: FrCurve | null = null;
  let measurementSource: "none" | "room" | "headphone" = "none";
  let grid = targetGrid();
  if (primaryKind === "room" && input.room?.result) {
    const rm = roomMeasuredCurve(input.room.result, input.eqSplit, input.eqActiveChannel);
    if (rm) {
      measurement = rm;
      measurementSource = "room";
    }
  } else if ((primaryKind === "headphone" || primaryKind === "iem") && input.ownHpCurve) {
    // Fejhallgató mérés: simítva a meglévő változó oktávszélességű simítóval (alterv 4.5)
    // Részletes nézetben a 24 pont/oktáv elmosná a keskeny csúcsokat, ezért minden görbe sűrűbb rácsra kerül
    if (input.smoothed === false) grid = makeLogGrid(20, 20000, 96);
    const interp = interpolateLogF(input.ownHpCurve, grid);
    measurement = { freq: grid, db: input.smoothed === false ? interp : smoothVariableOctave(grid, interp) };
    measurementSource = "headphone";
  }

  const hasMeasurement = measurement !== null;
  const resolvedNorm = resolveNormMode(input.norm, hasMeasurement, primaryKind);

  const bands: ResolvedTargetBand[] = [];
  for (const entry of activeEntries) {
    let rawCenterDb: number[] | null = null;
    let builtinRoom: BuiltinRoomTargetDef | null = null;
    let isApproximation = false;
    let isAutoEq = false;

    if (entry.id.startsWith("builtin:")) {
      const def = getBuiltinTarget(entry.id.slice("builtin:".length));
      if (!def) continue;
      if (isBuiltinRoomTarget(def)) {
        builtinRoom = def;
        // Alterv 4.1: ha van szobamérés és a cél megegyezik a motor célparamétereivel, a motor target_dbs görbéje az igazság
        const roomRes = input.room?.result;
        if (
          roomRes &&
          input.room &&
          roomParamsMatch(def.roomParams, input.room) &&
          Array.isArray(roomRes.target_dbs) &&
          roomRes.target_dbs.length === roomRes.freqs.length &&
          roomRes.freqs.length >= 2
        ) {
          rawCenterDb = interpolateLogF({ freq: roomRes.freqs, db: roomRes.target_dbs }, grid);
        } else {
          rawCenterDb = evaluateBuiltinTarget(def, grid);
        }
      } else {
        isApproximation = true;
        rawCenterDb = evaluateBuiltinTarget(def, grid);
      }
    } else if (entry.id.startsWith("lib:")) {
      const doc = input.libraryItems.find((d) => d.id === entry.id.slice("lib:".length));
      if (!doc) continue;
      rawCenterDb = evaluateTarget(doc, grid);
    } else if (entry.id.startsWith("autoeq:")) {
      const name = entry.id.slice("autoeq:".length);
      const curve = input.remoteCurves[name];
      if (!curve) continue;
      isAutoEq = true;
      rawCenterDb = interpolateLogF(curve, grid);
    }

    if (!rawCenterDb) continue;

    const bandCurve = buildTargetBand({
      freq: grid,
      rawCenterDb,
      kind: entry.kind,
      tolerance: input.tolerance,
      norm: resolvedNorm,
      tiltDbPerOct: input.tiltDbPerOct,
    });

    bands.push({
      ...bandCurve,
      id: entry.id,
      slot: entry.slot,
      kind: entry.kind,
      active: entry.slot === chosenEntry?.slot,
      builtinRoom,
      isApproximation,
      isAutoEq,
    });
  }

  if (bands.length === 0 && !(solo && measurementSource === "headphone")) {
    return {
      bands: [],
      activeBand: null,
      mode: "none",
      measurementSource: "none",
      resolvedNorm: "1k",
      yAxisLabelKey: yAxisLabelKeyForNorm("1k", false),
      expected: null,
      expectedSource: "eq",
    };
  }

  // Ha az eredeti chosenEntry betöltés alatt állt (pl. még letöltődő AutoEq cél), az első kész sáv legyen aktív
  if (bands.length > 0 && !bands.some((b) => b.active)) {
    bands[0] = { ...bands[0]!, active: true };
  }
  const activeBand = bands.find((b) => b.active) ?? null;

  const filter = measurement && input.filterResponse ? input.filterResponse(grid) : null;
  const expected = measurement
    ? computeExpectedCurve({
        grid,
        measurement,
        bands: input.activeEqBands,
        sampleRate: input.sampleRate,
        norm: resolvedNorm,
        eqEnabled: filter ? false : input.eqEnabled,
        extra: filter,
      })
    : null;

  return {
    bands,
    activeBand,
    mode: expected ? "expected" : "guide",
    measurementSource,
    resolvedNorm,
    yAxisLabelKey: yAxisLabelKeyForNorm(resolvedNorm, Boolean(expected)),
    expectedSource: filter ? "filter" : "eq",
    expected: expected
      ? {
          freq: expected.freq,
          measuredNormDb: expected.measuredNormDb,
          expectedDb: expected.expectedDb,
          diffDb:
            measurementSource === "headphone" && activeBand
              ? expected.measuredNormDb.map((v, i) => v - activeBand.center[i]!)
              : null,
        }
      : null,
  };
}

/** A célréteg függőleges terjedelme [lo, hi] a megadott frekvenciaablakban (J1 kiterjesztéshez). */
export function computeOverlayExtent(
  overlay: EqTargetOverlayResult,
  fMin: number,
  fMax: number,
  nyquist: number,
  vis: OverlayVisibility = { measured: false, target: true, expected: true },
  diffStyle: "line" | "band" = "line"
): { lo: number; hi: number } | null {
  if (overlay.mode === "none") return null;
  // A mérések 15 kHz fölötti zuhanása ne nyissa ki a skálát: ami ott kilóg, a rajzterület szélén levágódik
  if (overlay.measurementSource === "headphone") {
    fMin = Math.max(fMin, 20);
    fMax = Math.min(fMax, 15000);
  }
  const e = overlay.expected;
  const curve = (db: readonly number[]) => targetOverlayExtent([], { freq: e!.freq, db }, fMin, fMax, nyquist);
  const parts = [
    targetOverlayExtent(
      vis.target ? overlay.bands : [],
      e && vis.expected ? { freq: e.freq, db: e.expectedDb } : null,
      fMin,
      fMax,
      nyquist
    ),
    e && vis.measured ? curve(e.measuredNormDb) : null,
  ];
  if (vis.diff && e?.diffDb) {
    // A sáv a mért és a cél között áll, a vonal a 0 dB körül
    if (diffStyle === "line") parts.push(curve(e.diffDb));
    else parts.push(curve(e.measuredNormDb), curve(overlay.activeBand!.center));
  }
  return parts.reduce<{ lo: number; hi: number } | null>(
    (a, b) => (a && b ? { lo: Math.min(a.lo, b.lo), hi: Math.max(a.hi, b.hi) } : (a ?? b)),
    null
  );
}
