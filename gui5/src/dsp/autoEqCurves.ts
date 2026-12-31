/**
 * Egy AutoEq-listából betöltött EQ mért görbéje és célja. A cél az, amelyikre az AutoEq az EQ-t készítette: ezt a
 * mérésfájl `target` oszlopa mondja meg. Ha a fájlban nincs ilyen, a mérőfejhez ajánlott célgörbe jön, `exact: false`
 * jelzéssel; ismeretlen mérőfejnél ilyenkor nincs cél, a felhasználó választ.
 */
import { interpolateLogF, levelAlignOffset, makeLogGrid, type FrCurve } from "@/dsp/headphoneTarget";
import {
  classifyLoadError,
  loadAutoEqTarget,
  measurementCacheKey,
  readCachedCurve,
  targetCacheKey,
  writeCachedCurve,
  type HpLoadErrorInfo,
} from "@/dsp/hpCurveCache";
import {
  classifyIndexItem,
  downloadAutoEqMeasurementFile,
  fileTargetName,
  FLAT_TARGET_ID,
  ownerFromIndexItem,
  rawMeasurementAvailable,
  targetsForRig,
  type AutoEqTargetName,
  type IndexItemLike,
} from "@/dsp/rigMap";

export interface AutoEqCurveSet {
  measurement: FrCurve | null;
  /** Miért nincs mérés; `no_raw`: a mérő nem adott közre nyers adatot. */
  measurementError: HpLoadErrorInfo | null;
  /** A cél neve az `autoeq:` előtag nélkül; null: nem állapítható meg, a felhasználó választ. */
  targetName: string | null;
  targetCurve: FrCurve | null;
  /** Igaz: biztosan ez az a cél, amelyikre az EQ készült. Hamis: a mérőfejhez ajánlott. */
  exact: boolean;
}

/**
 * Ennyi dB-en belül ugyanaz a cél. Mérve 2026-12-28-án, forráscsoportonként egy mérésen: az azonos cél legfeljebb
 * 0,06 dB-lel tért el (kerekítés), a legközelebbi másik 1,38 dB-lel.
 */
const SAME_TARGET_DB = 0.3;

export function sameTargetShape(a: FrCurve, b: FrCurve): boolean {
  const grid = makeLogGrid();
  const da = interpolateLogF(a, grid);
  const db = interpolateLogF(b, grid);
  const offset = levelAlignOffset(grid, da, db);
  return da.every((v, i) => Math.abs(v + offset - db[i]!) <= SAME_TARGET_DB);
}

/** A mérőfejhez ajánlott célgörbe neve; ismeretlen mérőfejnél is ad nevet, az csak összevetésre való. */
export function recommendedTargetName(item: IndexItemLike): AutoEqTargetName | null {
  const { rig, form } = classifyIndexItem(item);
  const first = targetsForRig(rig, form)[0];
  return first && first !== FLAT_TARGET_ID ? first : null;
}

const nameKey = (s: string) => s.toLowerCase().replace(/[\s\-\u2010-\u2015]+/g, "");

/**
 * Az azonos gyártójú és nevű fejhallgató első, nyers méréssel bíró sora az AutoEq-indexben. Szándékosan csak pontos
 * egyezés (kis-nagybetű, szóköz és kötőjel nem számít): a hasonló nevű változat más fejhallgató. Ha az OPRA `details`
 * mezője megnevezi a mérőt („Measured by …”), az ő sora nyer.
 */
export function findSameNameMeasurement<T extends IndexItemLike>(
  index: readonly T[],
  vendor: string,
  product: string,
  details = ""
): T | null {
  const key = nameKey(`${vendor} ${product}`);
  const same = index.filter((it) => nameKey(it.name) === key && rawMeasurementAvailable(it));
  const named = nameKey(details);
  return same.find((it) => named.includes(`measuredby${nameKey(ownerFromIndexItem(it))}`)) ?? same[0] ?? null;
}

/** Letöltés (vagy a helyi másolat). Csak felhasználói kattintásra hívandó; hibára nem dob, az eredmény mondja meg. */
export async function loadAutoEqCurveSet(item: IndexItemLike): Promise<AutoEqCurveSet> {
  const hasRaw = rawMeasurementAvailable(item);
  const rigKnown = classifyIndexItem(item).rig !== "unknown";
  const recommended = recommendedTargetName(item);
  const own = fileTargetName(item);

  const namedPending: Promise<FrCurve | null> =
    recommended && (hasRaw || rigKnown)
      ? loadAutoEqTarget(recommended).then((r) => r.curve, () => null)
      : Promise.resolve(null);

  let measurement = hasRaw ? (readCachedCurve(measurementCacheKey(item))?.curve ?? null) : null;
  let fileTarget = hasRaw ? (readCachedCurve(targetCacheKey(own))?.curve ?? null) : null;
  let measurementError: HpLoadErrorInfo | null = hasRaw ? null : { kind: "no_raw" };
  if (hasRaw && !(measurement && fileTarget)) {
    try {
      const file = await downloadAutoEqMeasurementFile(item);
      measurement = file.measurement;
      fileTarget = file.target ?? fileTarget;
      writeCachedCurve(measurementCacheKey(item), measurement);
    } catch (e: unknown) {
      if (!measurement) measurementError = classifyLoadError(e);
    }
  }

  const named = await namedPending;
  if (fileTarget) {
    if (named && sameTargetShape(fileTarget, named)) {
      return { measurement, measurementError, targetName: recommended, targetCurve: named, exact: true };
    }
    writeCachedCurve(targetCacheKey(own), fileTarget);
    return { measurement, measurementError, targetName: own, targetCurve: fileTarget, exact: true };
  }
  if (!rigKnown || !recommended) {
    return { measurement, measurementError, targetName: null, targetCurve: null, exact: false };
  }
  return { measurement, measurementError, targetName: recommended, targetCurve: named, exact: false };
}
