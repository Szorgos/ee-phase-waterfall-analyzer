import { ArrowLeft, Headphones, Tags, Waves } from "lucide-react";
import type { TolerancePreset } from "@/dsp/targetBand";
import { HelpLink } from "@/help/HelpLink";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import type { ViewSlots } from "@/types/layout";
import { CompareInspector } from "./CompareInspector";
import { CompareStage } from "./CompareStage";
import type { CompareNormMode } from "./compareMath";
import { useCompareStore } from "./compareStore";

/** Az Eszközök › Összevetés oldal megnyitása bárhonnan (Eszközök kártya vagy EQ „Cél” panel). */
export function openCompareView(): void {
  const app = useAppStore.getState();
  if (app.activeView !== "tools") app.setActiveView("tools");
  app.setToolsPage("compare");
}

function CompareToolbar() {
  const lang = useAppStore((s) => s.lang);
  const setToolsPage = useAppStore((s) => s.setToolsPage);

  const norm = useCompareStore((s) => s.norm);
  const smoothing = useCompareStore((s) => s.smoothing);
  const showBandLabels = useCompareStore((s) => s.showBandLabels);
  const tolerance = useCompareStore((s) => s.tolerance);
  const setNorm = useCompareStore((s) => s.setNorm);
  const setSmoothing = useCompareStore((s) => s.setSmoothing);
  const setShowBandLabels = useCompareStore((s) => s.setShowBandLabels);
  const setTolerance = useCompareStore((s) => s.setTolerance);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  return (
    <div className="flex items-center gap-2 flex-wrap w-full" data-testid="hpc-toolbar">
      <button
        type="button"
        className="aq-btn aq-eq-ctl-sm"
        onClick={() => setToolsPage("cards")}
        data-testid="btn-hpc-back"
      >
        <ArrowLeft size={13} aria-hidden="true" />
        <span>{t("nav.tools")}</span>
      </button>

      <div className="flex items-center gap-1.5 text-[13px] font-semibold text-ink me-2">
        <Headphones size={14} className="text-accent shrink-0" aria-hidden="true" />
        <span>{t("hpc.pageTitle")}</span>
      </div>
      <HelpLink topic="tool.compare" short />

      {/* Normalizálás */}
      <label className="flex items-center gap-1.5 text-[11.5px] text-ink-muted">
        <span>{t("eqTarget.norm")}</span>
        <select
          className="aq-select aq-eq-ctl-sm"
          value={norm}
          onChange={(e) => setNorm(e.target.value as CompareNormMode)}
          data-testid="select-hpc-norm"
        >
          <option value="band_200_4k">{t("eqTarget.normBandHp")}</option>
          <option value="1k">{t("eqTarget.norm1k")}</option>
          <option value="500">{t("eqTarget.norm500")}</option>
        </select>
      </label>

      {/* Simítás kapcsoló: a felirat a tényleges szélességet mondja (terv 2.5) */}
      <button
        type="button"
        className={`aq-btn aq-eq-ctl-sm ${smoothing ? "aq-btn-primary" : ""}`}
        aria-pressed={smoothing}
        title={t("hpc.smoothingTitle")}
        onClick={() => setSmoothing(!smoothing)}
        data-testid="hpc-smoothing"
      >
        <Waves size={12} aria-hidden="true" />
        <span>{smoothing ? t("hpc.smoothingOn") : t("hpc.smoothingOff")}</span>
      </button>

      {/* Sávcímke-csík (alapból BE, 8.2/2 döntés) */}
      <button
        type="button"
        className={`aq-btn aq-eq-ctl-sm ${showBandLabels ? "aq-btn-primary" : ""}`}
        aria-pressed={showBandLabels}
        title={t("zoom.bandLabelsTitle")}
        onClick={() => setShowBandLabels(!showBandLabels)}
        data-testid="hpc-band-labels"
      >
        <Tags size={12} aria-hidden="true" />
        <span>{t("zoom.bandLabels")}</span>
      </button>

      {/* Tűréssáv szélessége */}
      <label className="flex items-center gap-1.5 text-[11.5px] text-ink-muted ms-auto">
        <span>{t("eqTarget.tolerance")}</span>
        <select
          className="aq-select aq-eq-ctl-sm"
          value={tolerance}
          onChange={(e) => setTolerance(e.target.value as TolerancePreset)}
          data-testid="select-hpc-tol"
        >
          <option value="tight">{t("eqTarget.tolTight")}</option>
          <option value="normal">{t("eqTarget.tolNormal")}</option>
          <option value="wide">{t("eqTarget.tolWide")}</option>
        </select>
      </label>
    </div>
  );
}

/** Eszközök › Összevetés slotok (a Mérés oldal mintájára: eszköztár, nagy vászon, inspektor). */
export function buildCompareViewSlots(): ViewSlots {
  return {
    toolbar: <CompareToolbar />,
    stage: <CompareStage />,
    inspector: <CompareInspector />,
  };
}
