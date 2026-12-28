/**
 * Az AutoEq-listából betöltött EQ mért és célgörbéjének bekötése: a letöltés eredménye a profilhoz és a grafikonra
 * kerül. Az EQ betöltése erre soha nem vár. Csak felhasználói kattintásból indul.
 */
import { loadAutoEqCurveSet, type AutoEqCurveSet } from "@/dsp/autoEqCurves";
import { readProfileMeasurement } from "@/dsp/profileTarget";
import type { IndexItemLike } from "@/dsp/rigMap";
import { patchProfileCurves, useDspStore } from "@/store/dspStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";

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
