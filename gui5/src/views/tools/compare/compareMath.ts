/**
 * Fejhallgató-összevetés számításai (J5 – tiszta függvények, 20 Hz–20 kHz log rácson).
 *
 * Új számítási modell nincs: a meglévő `interpolateLogF`, `smoothVariableOctave`, `compileBands`,
 * `evalCompiledAt`, `normalizeCurveDb` és `buildTargetBand` függvényekre épül.
 */
import {
  evaluateBuiltinTarget,
  getBuiltinTarget,
} from "@/dsp/builtinTargets";
import { compileBands, evalCompiledAt } from "@/dsp/eqMath";
import {
  interpolateLogF,
  smoothVariableOctave,
  type FrCurve,
} from "@/dsp/headphoneTarget";
import {
  buildTargetBand,
  normalizeCurveDb,
  yAxisLabelKeyForNorm,
  type TargetBandCurve,
  type TolerancePreset,
} from "@/dsp/targetBand";
import {
  evaluateTarget,
  targetGrid,
  type TargetCurveDoc,
  type TargetKind,
} from "@/dsp/targetLibrary";
import type { DrawableTargetBand } from "@/components/charts/TargetBandLayer";
import type { EqBandPayload } from "@/ws/protocol";

export type CompareNormMode = "band_200_4k" | "1k" | "500";

export const MAX_COMPARE_TARGET_BANDS = 3;

/** A függőleges tengely feliratának i18n-kulcsa a választott normalizáláshoz (alterv 3b-2/9). */
export function yAxisLabelKeyForCompareNorm(mode: CompareNormMode): string {
  return yAxisLabelKeyForNorm(mode, true);
}

/**
 * Egy cél-azonosító (`builtin:...`, `lib:...`, `autoeq:...`) feloldása nyers dB-tömbre a közös rácson.
 * Kizárólag fejhallgató (`headphone`) és fülhallgató (`iem`) célokra használatos.
 */
export function resolveHeadphoneTargetRaw(
  targetId: string | null,
  grid: readonly number[],
  libraryItems: readonly TargetCurveDoc[],
  remoteTargets: Readonly<Record<string, FrCurve>>
): { rawDb: number[]; kind: "headphone" | "iem" } | null {
  if (!targetId) return null;
  if (targetId.startsWith("builtin:")) {
    const def = getBuiltinTarget(targetId.slice("builtin:".length));
    if (!def || def.kind === "room") return null;
    return { rawDb: evaluateBuiltinTarget(def, grid), kind: def.kind };
  }
  if (targetId.startsWith("lib:")) {
    const doc = libraryItems.find((d) => d.id === targetId.slice("lib:".length));
    if (!doc) return null;
    const k: TargetKind = doc.meta.kind ?? (doc.meta.form === "in-ear" || doc.meta.form === "earbud" ? "iem" : "headphone");
    if (k === "room") return null;
    return { rawDb: evaluateTarget(doc, grid), kind: k };
  }
  if (targetId.startsWith("autoeq:")) {
    const name = targetId.slice("autoeq:".length);
    const curve = remoteTargets[name];
    if (!curve) return null;
    const kind: "headphone" | "iem" = name.toLowerCase().includes("in-ear") ? "iem" : "headphone";
    return { rawDb: interpolateLogF(curve, grid), kind };
  }
  return null;
}

export interface ComputedHeadphoneSeries {
  id: string;
  colorIndex: number;
  freq: number[];
  /** Nyers (vagy simított) mért görbe, normalizálva. */
  rawDb: number[];
  /** A kiválasztott célgörbe normalizálva (vagy null, ha nincs cél). */
  targetDb: number[] | null;
  /** A célsáv (`lo`, `center`, `hi`), ha van cél. */
  targetBand: TargetBandCurve | null;
  targetId: string | null;
  /** Az EQ javítási görbéje (dB, preamp nélkül; null, ha nincs javítás). */
  eqDb: number[] | null;
  /** Kiegyenlített görbe (`nyers + EQ`, normalizálva; null, ha nincs javítás). */
  equalizedDb: number[] | null;
  /** Hiba görbe (`nyers − cél`, normalizálás után; null, ha nincs cél). */
  errorDb: number[] | null;
}

export interface ComputeHeadphoneSeriesInput {
  id: string;
  colorIndex: number;
  rawCurve: FrCurve;
  targetId: string | null;
  targetKindFallback: "headphone" | "iem";
  eqBands: readonly EqBandPayload[] | null;
  norm: CompareNormMode;
  smoothing: boolean;
  tolerance: TolerancePreset;
  sampleRate: number;
  libraryItems: readonly TargetCurveDoc[];
  remoteTargets: Readonly<Record<string, FrCurve>>;
}

/**
 * Egy fejhallgató öt görbéjének (nyers, cél, EQ, kiegyenlített, hiba) kiszámítása a közös 20 Hz–20 kHz rácson.
 * - A `smoothing` a nyers, a kiegyenlített és a hiba görbére hat; a cél és az EQ eleve sima.
 * - Javítás (`eqBands`) nélkül `eqDb` és `equalizedDb` null.
 * - Cél nélkül `targetDb`, `targetBand` és `errorDb` null.
 */
export function computeHeadphoneSeries(input: ComputeHeadphoneSeriesInput): ComputedHeadphoneSeries {
  const grid = targetGrid();
  const interpRaw = interpolateLogF(input.rawCurve, grid);
  const baseMeasured = input.smoothing ? smoothVariableOctave(grid, interpRaw) : interpRaw;
  const { db: rawDb } = normalizeCurveDb(grid, baseMeasured, input.norm);

  const resolvedTgt = resolveHeadphoneTargetRaw(
    input.targetId,
    grid,
    input.libraryItems,
    input.remoteTargets
  );

  let targetBand: TargetBandCurve | null = null;
  let targetDb: number[] | null = null;
  let errorDb: number[] | null = null;

  if (resolvedTgt) {
    targetBand = buildTargetBand({
      freq: grid,
      rawCenterDb: resolvedTgt.rawDb,
      kind: resolvedTgt.kind,
      tolerance: input.tolerance,
      norm: input.norm,
      tiltDbPerOct: 0,
    });
    targetDb = targetBand.center;
    errorDb = grid.map((_, i) => rawDb[i]! - targetDb![i]!);
  }

  let eqDb: number[] | null = null;
  let equalizedDb: number[] | null = null;

  if (input.eqBands && input.eqBands.length > 0) {
    const compiled = compileBands(input.eqBands, input.sampleRate);
    if (compiled.length > 0) {
      const nyq = input.sampleRate / 2;
      eqDb = grid.map((f) =>
        evalCompiledAt(compiled, Math.min(nyq * 0.999, Math.max(0.5, f)), input.sampleRate).magDb
      );
      const rawEqSum = grid.map((_, i) => baseMeasured[i]! + eqDb![i]!);
      equalizedDb = normalizeCurveDb(grid, rawEqSum, input.norm).db;
    }
  }

  return {
    id: input.id,
    colorIndex: input.colorIndex,
    freq: grid,
    rawDb,
    targetDb,
    targetBand,
    targetId: resolvedTgt ? input.targetId : null,
    eqDb,
    equalizedDb,
    errorDb,
  };
}

/**
 * Egyedi célsávok gyűjtése a kiválasztott fejhallgatókból (legfeljebb 3):
 * több fejhallgató közös célja egyetlen sávot ad; az első az aktív (kitöltött), a többi körvonal.
 */
export function collectUniqueTargetBands(
  seriesList: readonly ComputedHeadphoneSeries[]
): DrawableTargetBand[] {
  const seen = new Set<string>();
  const out: DrawableTargetBand[] = [];
  for (const s of seriesList) {
    if (!s.targetId || !s.targetBand) continue;
    if (seen.has(s.targetId)) continue;
    seen.add(s.targetId);
    out.push({
      id: s.targetId,
      freq: s.targetBand.freq,
      lo: s.targetBand.lo,
      center: s.targetBand.center,
      hi: s.targetBand.hi,
      active: out.length === 0,
    });
    if (out.length >= MAX_COMPARE_TARGET_BANDS) break;
  }
  return out;
}

/** Egy görbe értékének leolvasása adott frekvencián (kurzor-kiolvasáshoz). */
export function sampleCurveAtFreq(freq: readonly number[], db: readonly number[], fHz: number): number {
  return interpolateLogF({ freq: freq as number[], db: db as number[] }, [fHz])[0] ?? 0;
}
