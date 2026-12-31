/**
 * A grafikon alatti egy magyarázó sor arról, melyik célhoz készült az EQ (a tulajdonos kérése, 2026-12-31). Egyszerre
 * legfeljebb egy mondat, fontossági sorrendben: más kivitel, nincs görbe, nem tudni, más a látszó cél, mélyhatár.
 * A sor helye a mondat nélkül is megmarad, hogy célváltáskor a grafikon mérete ne ugráljon.
 */
import { useMemo } from "react";
import { SlidersHorizontal } from "lucide-react";
import { evaluateBuiltinTarget, getBuiltinTarget } from "@/dsp/builtinTargets";
import { EQ_FOR_LOW_SHORT_DB, eqForTargetName, eqVsTarget } from "@/dsp/eqFor";
import { makeLogGrid, type FrCurve } from "@/dsp/headphoneTarget";
import { readCachedCurve, targetCacheKey } from "@/dsp/hpCurveCache";
import { readProfileMeasurement } from "@/dsp/profileTarget";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useEqFitRequest } from "@/store/eqFitRequest";
import { useSystemStore } from "@/store/systemStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { headphoneMeasurementShown, useTargetOverlayStore } from "@/store/targetOverlayStore";
import { targetLabel } from "./targetOptions";
import { useEqFor } from "./useEqFor";

/** A letöltött AutoEq-cél görbéje: a grafikon tárából, vagy a helyi másolatból (hálózat nélkül). */
function autoEqCurve(id: string): FrCurve | null {
  const name = id.slice("autoeq:".length);
  return useTargetOverlayStore.getState().remoteCurves[name] ?? readCachedCurve(targetCacheKey(name))?.curve ?? null;
}

export function EqForNote() {
  const lang = useAppStore((s) => s.lang);
  const sampleRate = useAppStore((s) => s.sampleRate ?? 48000);
  const eqFor = useEqFor();
  const libItems = useTargetLibrary((s) => s.items);
  const hpShown = useTargetOverlayStore((s) => headphoneMeasurementShown(s, libItems));
  const targetId = useTargetOverlayStore((s) => s.slots[s.activeSlot] ?? s.slots.find(Boolean) ?? null);
  const curve = useTargetOverlayStore((s) => s.ownHpCurve);
  const remoteCurves = useTargetOverlayStore((s) => s.remoteCurves);
  const entry = useDspStore((s) => (s.presetsDoc.active ? s.presetsDoc.presets[s.presetsDoc.active] : undefined));
  const convOn = useDspStore((s) => s.modules.convolver);
  const eqOn = useDspStore((s) => s.modules.eq);
  const bands = useDspStore((s) => (s.eqSplit && s.eqActiveChannel === "R" ? s.bandsR : s.bands));

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const made = eqFor?.state === "ok" ? eqFor.id : undefined;

  const lowShort = useMemo(() => {
    if (!made || made !== targetId || !curve || !eqOn || entry?.kind !== "autoeq") return false;
    const target = made.startsWith("autoeq:") ? autoEqCurve(made) : null;
    return target !== null && eqVsTarget(curve, target, bands, sampleRate).lowShortDb > EQ_FOR_LOW_SHORT_DB;
    // A `remoteCurves` azért függőség, mert a cél görbéje később is megérkezhet
  }, [made, targetId, curve, eqOn, entry?.kind, bands, sampleRate, remoteCurves]);

  if (!eqFor || !hpShown || convOn) return null;

  const libName = (id: string) => targetLabel(t, id, libItems);
  const name = () => eqForTargetName(t, eqFor, libName);
  const other = Boolean(targetId) && made !== targetId;
  const text = eqFor.variant
    ? t("eqFor.variant", { detail: eqFor.variant })
    : eqFor.state === "nocurve"
      ? t("eqFor.nocurve", { target: name() })
      : eqFor.state === "unsure"
        ? t("eqFor.unsure")
        : made && other
          ? t("eqFor.other", { target: name() })
          : lowShort
            ? t("eqFor.low")
            : null;

  const meas = readProfileMeasurement(entry);
  const makeForShown = () => {
    if (!meas || !targetId) return;
    const builtin = targetId.startsWith("builtin:") ? getBuiltinTarget(targetId.slice("builtin:".length)) : undefined;
    const grid = makeLogGrid();
    const seedCurve = builtin
      ? { freq: grid, db: evaluateBuiltinTarget(builtin, grid) }
      : targetId.startsWith("autoeq:")
        ? autoEqCurve(targetId)
        : null;
    useEqFitRequest
      .getState()
      .ask(
        { name: meas.name, path: meas.path, source: meas.source },
        { id: targetId, label: libName(targetId) ?? targetId, curve: seedCurve }
      );
    useSystemStore.getState().openModal("importAutoEq");
  };

  return (
    <div className="aq-curve-note aq-eqfor-note" data-testid="eqfor-row">
      {text && (
        <span className="aq-target-download-text" role="status" data-testid="eqfor-note">
          {text}
        </span>
      )}
      {text && other && meas && (
        <button type="button" className="aq-btn" onClick={makeForShown} data-testid="btn-eqfor-make">
          <SlidersHorizontal size={13} aria-hidden="true" />
          <span>{t("eqFor.make")}</span>
        </button>
      )}
    </div>
  );
}
