import { useState } from "react";
import { ZoomIn, ZoomOut } from "lucide-react";
import { useChartPrefs } from "@/components/chart/chartPrefs";
import { ChartRangeButton } from "@/components/chart/ChartRangeButton";
import { CONV_CHART_ID, convZoom } from "@/dsp/convolverView";
import { ReasonButton } from "@/components/ReasonButton";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { openMeasureView } from "@/views/measure/navigation";
import { EqSpectrumCanvas, type FilterStageInfo } from "./EqSpectrumCanvas";
import { EqTargetPopover } from "./EqTargetPopover";
import { ConvolverIrCanvas } from "./ModuleStageCanvas";
import { TargetDownloadNotice } from "./TargetDownloadNotice";

type StageTab = "curve" | "impulse";

/**
 * A Convolver színpada (P11, 2026-12-24; a tulajdonos: „a célgörbét nem látom és a mért eredményt sem vetíti rá”).
 * Fő elem a frekvenciagörbe, az Equalizer nézet rajzolójával: a betöltött szűrő görbéje, a célsáv, a tárolt mérés és a
 * várható eredmény (számított). Az impulzusválasz egy váltóval érhető el. A görbe itt nem szerkeszthető.
 */
export function ConvolverStage() {
  const lang = useAppStore((s) => s.lang);
  const ir = useDspStore((s) => s.ir);
  const [tab, setTab] = useState<StageTab>("curve");
  const [info, setInfo] = useState<FilterStageInfo | null>(null);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const setZoom = useChartPrefs((s) => s.setZoom);
  const stage = info?.stage;
  const zoomBy = (factor: number) => {
    if (stage) setZoom(CONV_CHART_ID, convZoom(useChartPrefs.getState().zoom[CONV_CHART_ID], stage.view, "x", 0.5, factor));
  };

  // A teendő mondata: mi hiányzik ahhoz, hogy a cél, a mérés és a várható eredmény is látsszon
  const hint: { key: string; action?: "measure" } | null =
    !info || tab !== "curve"
      ? null
      : info.mode === "none"
        ? { key: "cv.stage.noTarget" }
        : info.mode === "guide"
          ? info.targetKind === "room"
            ? { key: "cv.stage.noMeasRoom", action: "measure" }
            : { key: "cv.stage.noMeasHp" }
          : null;

  return (
    <div className="aq-conv-stage" data-testid="convolver-stage" data-tab={tab}>
      <div className="aq-conv-stage-head">
        <span className="aq-conv-stage-title">{t(tab === "curve" ? "cv.stage.curveTitle" : "cv.preview")}</span>
        {ir && (
          <span className="aq-conv-stage-meta" data-testid="conv-stage-meta">
            {ir.name} · {ir.sr} Hz · {ir.channels}ch · {Math.round((ir.frames / Math.max(1, ir.sr)) * 1000)} ms
          </span>
        )}
        <span className="aq-conv-stage-tools">
          {/* A célsáv választója ugyanaz a gomb, mint az Equalizer fejlécében */}
          {tab === "curve" && <EqTargetPopover />}
          {/* A nézet: magától a görbékhez igazodik; kézi nagyítás, eltolás vagy beírt határ után az „Igazítás” állítja vissza */}
          {tab === "curve" && stage && (
            <span className="aq-conv-stage-view">
              <button
                type="button"
                className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-icon-btn"
                onClick={() => zoomBy(1 / 1.5)}
                aria-label={t("zoom.out")}
                title={t("zoom.out")}
                data-testid="btn-conv-zoom-out"
              >
                <ZoomOut size={13} aria-hidden="true" />
              </button>
              <button
                type="button"
                className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-icon-btn"
                onClick={() => zoomBy(1.5)}
                aria-label={t("zoom.in")}
                title={t("zoom.in")}
                data-testid="btn-conv-zoom-in"
              >
                <ZoomIn size={13} aria-hidden="true" />
              </button>
              <ReasonButton
                className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-fit-btn"
                onClick={() => setZoom(CONV_CHART_ID, null)}
                reason={stage.view.zoomed ? null : t("why.range")}
                data-attn={stage.outOfView ? "true" : undefined}
                title={t(stage.outOfView ? "zoom.fitAttnTitle" : "cv.stage.fitTitle")}
                data-testid="btn-conv-fit"
              >
                {t("cv.stage.fit")}
              </ReasonButton>
              <ChartRangeButton
                chartId={CONV_CHART_ID}
                axes={stage.axes}
                xTitle={t("chart.axis.freq")}
                yTitle={t("chart.axis.level")}
                className="aq-btn aq-btn-ghost aq-eq-ctl-sm"
                t={t}
              />
            </span>
          )}
          <span className="aq-seg" role="group" aria-label={t("cv.stage.tabsLabel")} data-testid="conv-stage-tabs">
            <button
              type="button"
              aria-pressed={tab === "curve"}
              onClick={() => setTab("curve")}
              data-testid="btn-conv-stage-curve"
            >
              {t("cv.stage.tabCurve")}
            </button>
            <button
              type="button"
              aria-pressed={tab === "impulse"}
              onClick={() => setTab("impulse")}
              data-testid="btn-conv-stage-impulse"
            >
              {t("cv.stage.tabImpulse")}
            </button>
          </span>
        </span>
      </div>

      {tab === "curve" ? (
        <>
          {!ir && (
            <p className="aq-conv-stage-note" role="status" data-testid="conv-stage-no-ir">
              {t("cv.none")}
            </p>
          )}
          <EqSpectrumCanvas variant="filter" onFilterInfo={setInfo} />
          <TargetDownloadNotice />
          {hint && (
            <p className="aq-conv-stage-note" role="status" data-testid="conv-stage-hint" data-hint={hint.key}>
              <span>{t(hint.key)}</span>
              {hint.action === "measure" && (
                <button
                  type="button"
                  className="aq-btn aq-eq-ctl-sm"
                  onClick={() => openMeasureView()}
                  data-testid="btn-conv-stage-measure"
                >
                  {t("cv.stage.openMeasure")}
                </button>
              )}
            </p>
          )}
          {/* Jelmagyarázat: csak az szerepel benne, ami a képen most valóban látszik */}
          <ul className="aq-conv-legend" data-testid="conv-stage-legend" data-dimmed={info?.dimmed ? "true" : "false"}>
            {info?.hasFilter && (
              <li data-series="filter" data-dim={info.dimmed ? "true" : undefined} data-testid="conv-legend-filter">
                <i aria-hidden="true" />
                {t("cv.stage.legFilter")}
              </li>
            )}
            {info && info.mode !== "none" && (
              <li data-series="target" data-testid="conv-legend-target">
                <i aria-hidden="true" />
                {t("cv.stage.legTarget")}
              </li>
            )}
            {info?.mode === "expected" && (
              <li data-series="measured" data-testid="conv-legend-measured">
                <i aria-hidden="true" />
                {t("cv.stage.legMeasured")}
              </li>
            )}
            {info?.mode === "expected" && (
              <li data-series="expected" data-dim={info.dimmed ? "true" : undefined} data-testid="conv-legend-expected">
                <i aria-hidden="true" />
                {t(info.expectedWithFilter ? "cv.stage.legExpected" : "cv.stage.legExpectedNoFilter")}
              </li>
            )}
          </ul>
        </>
      ) : (
        <ConvolverIrCanvas />
      )}
    </div>
  );
}
