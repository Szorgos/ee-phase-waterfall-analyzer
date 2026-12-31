/**
 * Az AutoEq-listából betöltött EQ mért és célgörbéjének bekötése: a letöltés eredménye a profilhoz és a grafikonra
 * kerül. Az EQ betöltése erre soha nem vár. Csak felhasználói kattintásból indul.
 */
import { findSameNameMeasurement, loadAutoEqCurveSet, type AutoEqCurveSet } from "@/dsp/autoEqCurves";
import { downloadAutoEqIndexFallback } from "@/dsp/importApply";
import { readProfileMeasurement } from "@/dsp/profileTarget";
import { ownerFromIndexItem, type IndexItemLike } from "@/dsp/rigMap";
import { pairProfileMeasurement, patchProfileCurves, useDspStore } from "@/store/dspStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";
import { ensureLocalAutoEqIndexLoaded } from "@/utils/sharedScripts";

export type PairResult = { kind: "none" | "failed" } | { kind: "paired"; owner: string };

/**
 * OPRA-beállításhoz az azonos nevű fejhallgató AutoEq-mérése (az OPRA mérést nem ad). Csak a betöltés kattintásából
 * hívandó: a helyi index híján és a méréshez letöltést indít.
 */
export async function attachPairedMeasurement(
  profile: string,
  vendor: string,
  product: string,
  details: string
): Promise<PairResult> {
  let index = await ensureLocalAutoEqIndexLoaded();
  if (!index) {
    try {
      index = await downloadAutoEqIndexFallback();
    } catch {
      return { kind: "failed" };
    }
    if (index.length === 0) return { kind: "failed" };
  }
  const item = findSameNameMeasurement(index, vendor, product, details);
  if (!item) return { kind: "none" };
  pairProfileMeasurement(profile, item);
  const curves = await attachAutoEqCurves(profile, item, loadAutoEqCurveSet(item));
  return curves.measurement ? { kind: "paired", owner: ownerFromIndexItem(item) } : { kind: "failed" };
}

export async function attachAutoEqCurves(
  profile: string,
  item: IndexItemLike,
  pending: Promise<AutoEqCurveSet>
): Promise<AutoEqCurveSet> {
  useTargetOverlayStore.getState().curvesLoading(item);
  const curves = await pending;
  useTargetOverlayStore.getState().acceptCurves(item, curves);
  patchProfileCurves(profile, item, curves);
  return curves;
}

/** Az aktív profil mérésének (és ha nincs, a céljának) pótlása: a grafikon alatti gomb. */
export async function reloadActiveProfileCurves(): Promise<void> {
  const { active, presets } = useDspStore.getState().presetsDoc;
  const item = active ? readProfileMeasurement(presets[active]) : null;
  if (active && item) await attachAutoEqCurves(active, item, loadAutoEqCurveSet(item));
}
