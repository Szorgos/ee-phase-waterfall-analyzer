/**
 * Melyik célhoz készült a grafikonon látható fejhallgató-EQ. A profilban tárolt eredmény; a korábban mentett (eredmény
 * nélküli) profilnál csak akkor, ha a mérés AutoEq-célja ismert, és az EQ számmal is arra visz.
 */
import { useMemo } from "react";
import { EQ_FOR_MAX_RMS_DB, eqVsTarget, readEqFor, type EqFor } from "@/dsp/eqFor";
import { readCachedCurve, targetCacheKey } from "@/dsp/hpCurveCache";
import { readProfileMeasurement } from "@/dsp/profileTarget";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";

export function useEqFor(): EqFor | null {
  const entry = useDspStore((s) => (s.presetsDoc.active ? s.presetsDoc.presets[s.presetsDoc.active] : undefined));
  const curve = useTargetOverlayStore((s) => s.ownHpCurve);
  const ownPath = useTargetOverlayStore((s) => s.ownHeadphone?.path);
  const sampleRate = useAppStore((s) => s.sampleRate ?? 48000);

  return useMemo(() => {
    const meas = readProfileMeasurement(entry);
    if (!meas || meas.path !== ownPath) return null;
    const stored = readEqFor(entry);
    if (stored) return stored;
    if (entry?.kind !== "autoeq" || !meas.target || !curve) return null;
    const target = readCachedCurve(targetCacheKey(meas.target.slice("autoeq:".length)))?.curve;
    if (!target) return null;
    const { rmsDb } = eqVsTarget(curve, target, entry.bands ?? [], sampleRate);
    return rmsDb > EQ_FOR_MAX_RMS_DB ? null : { claim: "exact", state: "ok", id: meas.target };
  }, [entry, curve, ownPath, sampleRate]);
}
