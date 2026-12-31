import { Download } from "lucide-react";
import { recommendedTargetName } from "@/dsp/autoEqCurves";
import { readEqFor } from "@/dsp/eqFor";
import { EqForNote } from "./EqForNote";
import { readProfileMeasurement, targetKindOfId } from "@/dsp/profileTarget";
import { AUTOEQ_TARGET_NAMES, rawMeasurementAvailable, type AutoEqTargetName } from "@/dsp/rigMap";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { reloadActiveProfileCurves } from "@/store/autoEqCurves";
import { useDspStore } from "@/store/dspStore";
import { useTargetLibrary } from "@/store/targetLibraryStore";
import { headphoneMeasurementShown, useTargetOverlayStore } from "@/store/targetOverlayStore";

/**
 * Sorok a grafikon alatt. A letöltés sora (G3d): a profil mérése vagy a kutatási célgörbéje nincs meg ezen a gépen, ezért
 * nem rajzolódik ki; letöltés csak kattintásra indulhat. A megjegyzés sora: mit jelent, amit a grafikon mutat (számított
 * eredmény), miért nincs mérés, és ha a cél csak a mérőfejhez ajánlott.
 */
export function TargetDownloadNotice() {
  const lang = useAppStore((s) => s.lang);
  const slots = useTargetOverlayStore((s) => s.slots);
  const activeSlot = useTargetOverlayStore((s) => s.activeSlot);
  const remoteCurves = useTargetOverlayStore((s) => s.remoteCurves);
  const remoteLoading = useTargetOverlayStore((s) => s.remoteLoading);
  const remoteErrors = useTargetOverlayStore((s) => s.remoteErrors);
  const hasCurve = useTargetOverlayStore((s) => s.ownHpCurve !== null);
  const measLoading = useTargetOverlayStore((s) => s.ownHpLoading);
  const measError = useTargetOverlayStore((s) => s.ownHpError);
  const loadResearchTarget = useTargetOverlayStore((s) => s.loadResearchTarget);
  const libItems = useTargetLibrary((s) => s.items);
  const hpShown = useTargetOverlayStore((s) => headphoneMeasurementShown(s, libItems));
  const entry = useDspStore((s) => (s.presetsDoc.active ? s.presetsDoc.presets[s.presetsDoc.active] : undefined));
  const eqOnly = useDspStore((s) => !s.modules.convolver);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const meas = readProfileMeasurement(entry);
  const targetId = slots[activeSlot] ?? slots.find(Boolean) ?? null;
  const kind = targetId ? targetKindOfId(targetId, libItems) : null;

  const measMissing = meas !== null && !hasCurve && rawMeasurementAvailable(meas);
  const missing = slots
    .filter((id): id is string => Boolean(id?.startsWith("autoeq:")))
    .map((id) => id.slice("autoeq:".length) as AutoEqTargetName)
    .filter((name) => AUTOEQ_TARGET_NAMES.includes(name) && !remoteCurves[name]);
  const targetLoading = missing.some((name) => remoteLoading[name]);
  const failed = missing.find((name) => remoteErrors[name]);
  const loading = measLoading || targetLoading;
  const retry = Boolean(measMissing ? measError : failed);

  const downloadText = measMissing
    ? measLoading
      ? t("imp.curvesLoading")
      : t(measError ? "eqTarget.measFailed" : "eqTarget.measMissing", { name: meas.name })
    : missing.length > 0
      ? targetLoading
        ? t("eqTarget.loadingResearch")
        : failed
          ? t("eqTarget.researchError", { name: failed })
          : t("tdl.text", { name: missing.join(", ") })
      : null;

  const notes: string[] = [];
  if (hpShown && eqOnly) notes.push(t("eqTarget.calcNote"));
  if (kind !== null && kind !== "room" && !hasCurve && !measMissing && entry) {
    notes.push(meas ? t("eqTarget.noRawNote", { source: meas.source }) : t("eqTarget.noMeasProfile"));
  }
  // Kész (letöltött) EQ mérés nélkül, cél sem választva: a fenti sorok egyike sem mondaná ki
  if (kind === null && !meas && !hasCurve && entry?.kind === "autoeq") notes.push(t("eqTarget.noMeasSetting"));
  // A forrás célját már ismerjük (vagy tudjuk, hogy nem ismerjük): a régi találgatásos mondatok elmaradnak
  const judged = readEqFor(entry)?.state !== undefined;
  if (!judged && meas?.recommended && targetId === `autoeq:${recommendedTargetName(meas)}`) notes.push(t("eqTarget.recommendedNote"));
  if (!judged && meas && !targetId && !loading) notes.push(t("hpc.targetUnknownRig"));

  return (
    <>
      <EqForNote />
      {downloadText && (
        <div className="aq-target-download" role="status" data-testid="target-download-notice">
          <span className="aq-target-download-text">{downloadText}</span>
          <button
            type="button"
            className="aq-btn"
            disabled={loading}
            aria-disabled={loading || undefined}
            onClick={() => {
              if (measMissing) void reloadActiveProfileCurves();
              for (const name of missing) void loadResearchTarget(name);
            }}
            data-testid="btn-target-download"
          >
            <Download size={13} aria-hidden="true" />
            <span>{retry ? t("tdl.retry") : t("tdl.btn")}</span>
          </button>
        </div>
      )}
      {notes.length > 0 && (
        <p className="aq-curve-note" data-testid="curve-note">
          {notes.join(" ")}
        </p>
      )}
    </>
  );
}
