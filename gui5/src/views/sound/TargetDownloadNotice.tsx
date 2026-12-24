import { Download } from "lucide-react";
import { AUTOEQ_TARGET_NAMES, type AutoEqTargetName } from "@/dsp/rigMap";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useTargetOverlayStore } from "@/store/targetOverlayStore";

/**
 * Sor a grafikon alatt (G3d): a kiválasztott, letölthető kutatási célgörbe nincs meg ezen a gépen, ezért nem
 * rajzolódik ki. Profilváltáskor a cél a profillal jön, letöltés viszont csak kattintásra indulhat: üres grafikon
 * helyett itt áll, hogy a cél letölthető, és a gomb hozzá.
 */
export function TargetDownloadNotice() {
  const lang = useAppStore((s) => s.lang);
  const slots = useTargetOverlayStore((s) => s.slots);
  const remoteCurves = useTargetOverlayStore((s) => s.remoteCurves);
  const remoteLoading = useTargetOverlayStore((s) => s.remoteLoading);
  const remoteErrors = useTargetOverlayStore((s) => s.remoteErrors);
  const loadResearchTarget = useTargetOverlayStore((s) => s.loadResearchTarget);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const missing = slots
    .filter((id): id is string => Boolean(id?.startsWith("autoeq:")))
    .map((id) => id.slice("autoeq:".length) as AutoEqTargetName)
    .filter((name) => AUTOEQ_TARGET_NAMES.includes(name) && !remoteCurves[name]);
  if (missing.length === 0) return null;

  const loading = missing.some((name) => remoteLoading[name]);
  const failed = missing.find((name) => remoteErrors[name]);

  return (
    <div className="aq-target-download" role="status" data-testid="target-download-notice">
      <span className="aq-target-download-text">
        {loading
          ? t("eqTarget.loadingResearch")
          : failed
            ? t("eqTarget.researchError", { name: failed })
            : t("tdl.text", { name: missing.join(", ") })}
      </span>
      <button
        type="button"
        className="aq-btn"
        disabled={loading}
        aria-disabled={loading || undefined}
        onClick={() => {
          for (const name of missing) void loadResearchTarget(name);
        }}
        data-testid="btn-target-download"
      >
        <Download size={13} aria-hidden="true" />
        <span>{failed ? t("tdl.retry") : t("tdl.btn")}</span>
      </button>
    </div>
  );
}
