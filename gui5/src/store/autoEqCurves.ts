/**
 * Az AutoEq-listából betöltött EQ mért és célgörbéjének bekötése: a letöltés eredménye a profilhoz és a grafikonra
 * kerül. Az EQ betöltése erre soha nem vár. Csak felhasználói kattintásból indul.
 */
import { findSameNameMeasurement, loadAutoEqCurveSet, type AutoEqCurveSet } from "@/dsp/autoEqCurves";
import { downloadAutoEqIndexFallback } from "@/dsp/importApply";
import {
  EQ_FOR_MAX_RMS_DB,
  eqVsTarget,
  harmanTargetName,
  parseOpraDetails,
  readEqFor,
  type EqFor,
} from "@/dsp/eqFor";
import { readProfileMeasurement } from "@/dsp/profileTarget";
import { ownerFromIndexItem, type AutoEqTargetName, type IndexItemLike } from "@/dsp/rigMap";
import { useAppStore } from "@/store/appStore";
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
  details: string,
  author = ""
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
  const { model } = parseOpraDetails(author, details);
  // oratory1990 beállításához az ő mérése kell; az AutoEQ a `details`-ben nevezi meg a mérőt
  const hint = /^oratory1990$/i.test(author.trim()) ? "Measured by oratory1990" : details;
  const variant = model ? findSameNameMeasurement(index, vendor, `${product} (${model})`, hint) : null;
  const item = variant ?? findSameNameMeasurement(index, vendor, product, hint);
  if (!item) return { kind: "none" };
  pairProfileMeasurement(profile, item, variant !== null);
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
  patchProfileCurves(profile, item, curves, await resolveEqFor(profile, item, curves));
  return curves;
}

/** A betöltéskor eldől, hogy a forrás által állított célt mutathatjuk-e: a görbe megvan, és az EQ tényleg arra visz. */
async function resolveEqFor(profile: string, item: IndexItemLike, curves: AutoEqCurveSet): Promise<EqFor | undefined> {
  const stored = readEqFor(useDspStore.getState().presetsDoc.presets[profile]);
  if (!stored) return undefined;
  const base: EqFor = {
    claim: stored.claim,
    ...(stored.name ? { name: stored.name } : {}),
    ...(stored.variant ? { variant: stored.variant } : {}),
  };
  if (base.claim === "named") return { ...base, state: "nocurve" };
  if (base.claim === "none") return { ...base, state: "unsure" };
  if (base.claim === "exact") {
    // Az AutoEq saját EQ-ja: a mérésfájl célja biztos, nincs mit ellenőrizni
    return curves.exact && curves.targetName && curves.targetCurve
      ? { ...base, state: "ok", id: `autoeq:${curves.targetName}` }
      : base;
  }
  let name: string | null = base.claim === "file" ? curves.targetName : harmanTargetName(item);
  if (base.claim === "harman" && !name) return { ...base, state: "nocurve" };
  if (!curves.measurement) return base;
  let target = curves.targetCurve;
  if (base.claim === "file") {
    if (!curves.exact || !name || !target) return { ...base, state: "unsure" };
  } else {
    await useTargetOverlayStore.getState().loadResearchTarget(name as AutoEqTargetName);
    target = useTargetOverlayStore.getState().remoteCurves[name!] ?? null;
    if (!target) return base;
  }
  const bands = useDspStore.getState().presetsDoc.presets[profile]?.bands ?? [];
  const { rmsDb } = eqVsTarget(curves.measurement, target!, bands, useAppStore.getState().sampleRate ?? 48000);
  return rmsDb > EQ_FOR_MAX_RMS_DB ? { ...base, state: "unsure" } : { ...base, state: "ok", id: `autoeq:${name}` };
}

/** Az aktív profil mérésének (és ha nincs, a céljának) pótlása: a grafikon alatti gomb. */
export async function reloadActiveProfileCurves(): Promise<void> {
  const { active, presets } = useDspStore.getState().presetsDoc;
  const item = active ? readProfileMeasurement(presets[active]) : null;
  if (active && item) await attachAutoEqCurves(active, item, loadAutoEqCurveSet(item));
}
