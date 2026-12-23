import { useState } from "react";
import { Maximize2, Minimize2, RotateCcw, ShieldAlert, Tags, ZoomIn, ZoomOut } from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { EQ_DECRAMP_MODES, EQ_GLOBAL_MODES } from "@/dsp/eqMath";
import { EQ_ZOOM_MAX } from "@/dsp/eqView";
import { FREQ_RANGE_OPTIONS, type FreqRangeId } from "@/dsp/freqAxis";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { QualityNote } from "./SoundQualityCard";
import { EqTargetPopover } from "./EqTargetPopover";
import { useAutoPreamp } from "./useAutoPreamp";

const DB_RANGES = [1, 3, 6, 12, 18, 24, 36, 48] as const;

const RANGE_I18N: Readonly<Record<FreqRangeId, string>> = {
  "1-24k": "zoom.range1_24k",
  "20-20k": "zoom.range20_20k",
  "0-24k": "zoom.range0_24k",
};

/**
 * V3 két soros EQ-vászonfejléc (F-029, F-030, J1, J2):
 * - 1. sor (kicsiben, a tulajdonos döntése): Equalizer BE/KI, EQ mód (+ élő korlát), Preamp érték, Auto Preamp.
 * - 2. sor (teljes 5.1.2 paritás + J2): két logikai csoportban (`2a` görbe/skála/csatorna, `2b` tartomány/sávcímke/zoom/nagy nézet),
 *   amely keskenyebb szélességen rendezetten kettétörik, így minden vezérlő egy kattintásra marad.
 */
export function EqHeaderControls() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");

  const eqOn = useDspStore((s) => s.modules.eq);
  const eqMode = useDspStore((s) => s.eqMode);
  const eqLowBands = useDspStore((s) => s.eqLowBands);
  const decramp = useDspStore((s) => s.decramp);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const eqActiveChannel = useDspStore((s) => s.eqActiveChannel);
  const showEqCurve = useDspStore((s) => s.showEqCurve);
  const showDelay = useDspStore((s) => s.showDelay);
  const showPhase = useDspStore((s) => s.showPhase);
  const eqDbRange = useDspStore((s) => s.eqDbRange);
  const eqAutoFit = useDspStore((s) => s.eqAutoFit);
  const eqFitAttn = useDspStore((s) => s.eqFitAttn);
  const eqZoomX = useDspStore((s) => s.eqZoomX);
  const eqFreqRange = useDspStore((s) => s.eqFreqRange);
  const showBandLabelsEq = useDspStore((s) => s.showBandLabelsEq);
  const eqExpanded = useDspStore((s) => s.eqExpanded);
  const preamp = useDspStore((s) => s.preamp);

  const setSelectedModule = useDspStore((s) => s.setSelectedModule);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setEqMode = useDspStore((s) => s.setEqMode);
  const setEqLowBands = useDspStore((s) => s.setEqLowBands);
  const setDecramp = useDspStore((s) => s.setDecramp);
  const setEqSplit = useDspStore((s) => s.setEqSplit);
  const setEqActiveChannel = useDspStore((s) => s.setEqActiveChannel);
  const setPreamp = useDspStore((s) => s.setPreamp);
  const setEqGraphOption = useDspStore((s) => s.setEqGraphOption);
  const setEqFreqRange = useDspStore((s) => s.setEqFreqRange);
  const setShowBandLabelsEq = useDspStore((s) => s.setShowBandLabelsEq);
  const fitEqView = useDspStore((s) => s.fitEqView);

  const [mergeConfirmOpen, setMergeConfirmOpen] = useState(false);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const autoInfo = useAutoPreamp();

  const handleFitY = () => fitEqView();
  const isPresetRange = DB_RANGES.some((r) => Math.abs(r - eqDbRange) < 0.01);

  const handleResetView = () => {
    setEqGraphOption({
      eqZoomX: 1,
      eqPanCenterU: 0.5,
      eqDbRange: 12,
      eqDbCenter: 0,
      eqAutoFit: true,
    });
    fitEqView();
  };

  /** Kattintás a fejlécbeli Preamp értékre: megnyitja az EQ-panelt és fókuszt ad az inspektor mezőjének. */
  const handleFocusPreamp = () => {
    setSelectedModule("eq");
    window.requestAnimationFrame(() => {
      const el = document.getElementById("ui5-preamp") as HTMLInputElement | null;
      if (el) {
        el.focus();
        el.select?.();
      }
    });
  };

  const clipWarn = eqOn && autoInfo.peakDb + preamp > 0.1;

  return (
    <div className="aq-eq-header" data-testid="eq-header-controls">
      {/* 1. sor (V3, tulajdonosi döntés): Equalizer BE/KI, EQ mód (+ élő korlát), Preamp érték, Auto Preamp */}
      <div className="aq-eq-header-row1">
        <div className="flex items-center gap-2 flex-wrap min-w-0">
          <button
            type="button"
            role="switch"
            aria-checked={eqOn}
            disabled={offline}
            aria-disabled={offline || undefined}
            className="aq-eq-chip"
            onClick={() => setModuleEnabled("eq", !eqOn)}
            data-testid="btn-eq-header-toggle"
          >
            <span className="aq-eq-chip-dot" aria-hidden="true" />
            <span>{eqOn ? t("eq.bypassOn") : t("eq.bypassOff")}</span>
          </button>

          <label className="flex items-center gap-1.5 text-[12px] text-ink-muted">
            <span>{t("strip.eqMode")}</span>
            <select
              className="aq-select aq-eq-ctl-sm"
              disabled={offline}
              aria-disabled={offline || undefined}
              value={eqMode}
              onChange={(e) => setEqMode(Number(e.target.value))}
              data-testid="select-eq-mode"
            >
              {EQ_GLOBAL_MODES.map((m) => (
                <option key={m.value} value={m.value}>
                  {m.label}
                </option>
              ))}
            </select>
          </label>
          {/* Csak FIR és FFT módban van hatása; régebbi motornál (null) nem látszik */}
          {eqLowBands !== null && (eqMode === 1 || eqMode === 2) && (
            <label
              className="flex items-center gap-1.5 text-[12px] text-ink-muted"
              title={`${t("eq.lowBandsExactHelp")}\n\n${t("eq.lowBandsLinearHelp")}`}
            >
              <span>{t("eq.lowBands")}</span>
              <select
                className="aq-select aq-eq-ctl-sm"
                disabled={offline}
                aria-disabled={offline || undefined}
                value={eqLowBands}
                onChange={(e) => setEqLowBands(e.target.value === "1" ? 1 : 0)}
                data-testid="select-eq-low-bands"
              >
                <option value={0} title={t("eq.lowBandsExactHelp")}>
                  {t("eq.lowBandsExact")}
                </option>
                <option value={1} title={t("eq.lowBandsLinearHelp")}>
                  {t("eq.lowBandsLinear")}
                </option>
              </select>
            </label>
          )}
          <QualityNote id="eq" />
        </div>

        <div className="flex items-center gap-2 ms-auto shrink-0">
          <button
            type="button"
            className="aq-eq-preamp-readout"
            title={t("eq.preampFocusTitle")}
            onClick={handleFocusPreamp}
            data-testid="btn-eq-preamp-focus"
          >
            <span className="text-ink-subtle text-[11px]">{t("eq.preamp")}</span>
            <span className="font-mono font-semibold text-[12px] tabular-nums text-ink">
              {preamp > 0 ? `+${preamp.toFixed(1)}` : preamp.toFixed(1)} dB
            </span>
          </button>

          <button
            type="button"
            className="aq-btn aq-eq-ctl-sm"
            disabled={offline}
            aria-disabled={offline || undefined}
            title={
              eqOn && autoInfo.peakDb > 0
                ? t("preamp.autoBtnTip", {
                    peak: autoInfo.peakDb.toFixed(1),
                    rec: Math.abs(autoInfo.recommendedPreamp).toFixed(1),
                  })
                : t("preamp.autoBtnTitle")
            }
            onClick={() => setPreamp(autoInfo.recommendedPreamp, "auto")}
            data-testid="btn-auto-preamp-header"
          >
            {clipWarn && (
              <ShieldAlert
                size={13}
                className="text-warn"
                aria-hidden="true"
                data-testid="auto-preamp-clip-warn-header"
              />
            )}
            <span>{t("preamp.autoBtn", { v: autoInfo.recommendedPreamp.toFixed(1) })}</span>
          </button>
        </div>
      </div>

      {/* 2. sor (teljes 5.1.2 eszközsor + J2): két logikai csoportban (`2a` és `2b`) */}
      <div className="aq-eq-header-row2">
        {/* 2a: Decramp, görbekapcsolók, ±dB / Igazít / Auto, Külön B/J */}
        <div className="aq-eq-header-grp">
          <label
            className="flex items-center gap-1 text-[11.5px] text-ink-muted"
            title={t("strip.decrampTitle")}
          >
            <span>{t("eq.decramp")}</span>
            <select
              className="aq-select aq-eq-ctl-sm"
              disabled={offline}
              aria-disabled={offline || undefined}
              value={decramp}
              onChange={(e) => setDecramp(Number(e.target.value))}
              data-testid="select-decramp"
            >
              {EQ_DECRAMP_MODES.map((m) => (
                <option key={m.value} value={m.value}>
                  {m.label}
                </option>
              ))}
            </select>
          </label>

          <div className="aq-eqbtns">
            <button
              type="button"
              className={`aq-btn aq-eq-ctl-sm ${showEqCurve ? "aq-btn-primary" : ""}`}
              aria-pressed={showEqCurve}
              title={t("eq.curveTitle")}
              onClick={() => setEqGraphOption({ showEqCurve: !showEqCurve })}
              data-testid="btn-toggle-eq-curve"
            >
              {t("eq.curveBtn")}
            </button>
            <button
              type="button"
              className={`aq-btn aq-eq-ctl-sm ${showDelay ? "aq-btn-primary" : ""}`}
              aria-pressed={showDelay}
              title={t("eq.delayTitle")}
              onClick={() => setEqGraphOption({ showDelay: !showDelay })}
              data-testid="btn-toggle-delay"
            >
              {t("eq.delayBtn")}
            </button>
            <button
              type="button"
              className={`aq-btn aq-eq-ctl-sm ${showPhase ? "aq-btn-primary" : ""}`}
              aria-pressed={showPhase}
              title={t("eq.phaseTitle")}
              onClick={() => setEqGraphOption({ showPhase: !showPhase })}
              data-testid="btn-toggle-phase"
            >
              {t("eq.phaseBtn")}
            </button>
          </div>

          <label className="flex items-center gap-1 text-[11.5px] text-ink-muted">
            <span className="sr-only">±dB</span>
            <select
              className="aq-select aq-eq-ctl-sm font-mono tabular-nums"
              value={isPresetRange ? String(DB_RANGES.find((r) => Math.abs(r - eqDbRange) < 0.01)) : "custom"}
              onChange={(e) => {
                if (e.target.value === "custom") return;
                setEqGraphOption({ eqDbRange: Number(e.target.value), eqAutoFit: false });
              }}
              aria-label="dB"
              data-testid="select-eq-db-range"
              data-range={eqDbRange}
            >
              {DB_RANGES.map((r) => (
                <option key={r} value={r}>
                  ±{r} dB
                </option>
              ))}
              {!isPresetRange && (
                <option value="custom" data-testid="opt-eq-db-custom">
                  ±{eqDbRange < 10 ? eqDbRange.toFixed(1) : Math.round(eqDbRange)} dB
                </option>
              )}
            </select>
          </label>

          <button
            type="button"
            className="aq-btn aq-eq-ctl-sm aq-eq-fit-btn"
            onClick={handleFitY}
            data-testid="btn-eq-fit-y"
            data-attn={eqFitAttn ? "true" : undefined}
            title={eqFitAttn ? t("zoom.fitAttnTitle") : t("zoom.fitTitle")}
          >
            {t("zoom.fit")}
          </button>

          <button
            type="button"
            className={`aq-btn aq-eq-ctl-sm ${eqAutoFit ? "aq-btn-primary" : ""}`}
            aria-pressed={eqAutoFit}
            title={t("zoom.autoTitle")}
            onClick={() => setEqGraphOption({ eqAutoFit: !eqAutoFit })}
            data-testid="btn-eq-autofit"
          >
            {t("zoom.auto")}
          </button>

          <button
            type="button"
            className={`aq-btn aq-eq-ctl-sm ${eqSplit ? "aq-btn-primary" : ""}`}
            disabled={offline}
            aria-disabled={offline || undefined}
            aria-pressed={eqSplit}
            title={eqSplit ? t("eq.mergeTitle") : t("eq.splitToggleTitle")}
            onClick={() => {
              if (eqSplit) setMergeConfirmOpen(true);
              else setEqSplit(true);
            }}
            data-testid="btn-eq-split"
          >
            {eqSplit ? t("eq.mergeBtn") : t("eq.splitBtn")}
          </button>

          {eqSplit && (
            <div className="aq-seg" role="group" aria-label={t("eq.splitActive")}>
              <button
                type="button"
                aria-pressed={eqActiveChannel === "L"}
                onClick={() => setEqActiveChannel("L")}
                data-testid="btn-eq-ch-l"
              >
                {t("eq.channelL")}
              </button>
              <button
                type="button"
                aria-pressed={eqActiveChannel === "R"}
                onClick={() => setEqActiveChannel("R")}
                data-testid="btn-eq-ch-r"
              >
                {t("eq.channelR")}
              </button>
            </div>
          )}
        </div>

        {/* 2b: J4 cél, J2 tartományválasztó, sávcímke-csík kapcsoló, 1–8× zoom, Reset, Nagy nézet */}
        <div className="aq-eq-header-grp aq-eq-header-grp-end">
          <EqTargetPopover />

          <select
            className="aq-select aq-eq-ctl-sm aq-eq-freq-select font-mono tabular-nums"
            value={eqFreqRange}
            onChange={(e) => setEqFreqRange(e.target.value as FreqRangeId)}
            aria-label={t("zoom.freqRange")}
            title={t("zoom.freqRange")}
            data-testid="select-eq-freq-range"
          >
            {FREQ_RANGE_OPTIONS.map((id) => (
              <option key={id} value={id}>
                {t(RANGE_I18N[id])}
              </option>
            ))}
          </select>

          <button
            type="button"
            className={`aq-btn aq-eq-ctl-sm ${showBandLabelsEq ? "aq-btn-primary" : ""}`}
            aria-pressed={showBandLabelsEq}
            title={t("zoom.bandLabelsTitle")}
            onClick={() => setShowBandLabelsEq(!showBandLabelsEq)}
            data-testid="btn-eq-band-labels"
          >
            <Tags size={12} aria-hidden="true" />
            <span>{t("zoom.bandLabels")}</span>
          </button>

          <div className="flex items-center gap-1">
            <button
              type="button"
              className="aq-btn aq-eq-ctl-sm aq-eq-icon-btn"
              aria-label={t("zoom.out")}
              title={t("zoom.out")}
              onClick={() =>
                setEqGraphOption({
                  eqZoomX: Math.max(1, Number((eqZoomX - 0.5).toFixed(2))),
                  eqAutoFit: false,
                })
              }
              data-testid="btn-eq-zoom-out"
            >
              <ZoomOut size={13} aria-hidden="true" />
            </button>
            <input
              type="range"
              min={1}
              max={EQ_ZOOM_MAX}
              step={0.1}
              value={eqZoomX}
              onChange={(e) => setEqGraphOption({ eqZoomX: Number(e.target.value), eqAutoFit: false })}
              className="aq-range aq-eq-zoom-slider"
              aria-label={t("zoom.sliderTitle")}
              title={t("zoom.sliderTitle")}
              data-testid="slider-eq-zoom"
            />
            <button
              type="button"
              className="aq-btn aq-eq-ctl-sm aq-eq-icon-btn"
              aria-label={t("zoom.in")}
              title={t("zoom.in")}
              onClick={() =>
                setEqGraphOption({
                  eqZoomX: Math.min(EQ_ZOOM_MAX, Number((eqZoomX + 0.5).toFixed(2))),
                  eqAutoFit: false,
                })
              }
              data-testid="btn-eq-zoom-in"
            >
              <ZoomIn size={13} aria-hidden="true" />
            </button>
            <span className="font-mono text-[11px] text-ink-muted tabular-nums min-w-[34px] text-end">
              {eqZoomX.toFixed(1)}×
            </span>
            <button
              type="button"
              className="aq-btn aq-eq-ctl-sm aq-eq-icon-btn"
              aria-label={t("zoom.reset")}
              title={t("zoom.reset")}
              onClick={handleResetView}
              data-testid="btn-eq-zoom-reset"
            >
              <RotateCcw size={13} aria-hidden="true" />
            </button>
            <button
              type="button"
              className="aq-btn aq-eq-ctl-sm aq-eq-icon-btn"
              aria-label={eqExpanded ? t("zoom.expandNormal") : t("zoom.expandBig")}
              title={eqExpanded ? t("zoom.expandNormal") : t("zoom.expandBig")}
              aria-pressed={eqExpanded}
              onClick={() => setEqGraphOption({ eqExpanded: !eqExpanded })}
              data-testid="btn-eq-expand"
            >
              {eqExpanded ? <Minimize2 size={13} aria-hidden="true" /> : <Maximize2 size={13} aria-hidden="true" />}
            </button>
          </div>
        </div>
      </div>

      <ConfirmDialog
        open={mergeConfirmOpen}
        onOpenChange={setMergeConfirmOpen}
        title={t("eq.mergeBtn")}
        description={t("eq.mergeConfirm")}
        confirmLabel={t("eq.mergeBtn")}
        danger
        onConfirm={() => setEqSplit(false)}
      />
    </div>
  );
}
