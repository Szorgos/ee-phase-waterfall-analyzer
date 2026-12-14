import { useState } from "react";
import { Maximize2, Minimize2, RotateCcw, ZoomIn, ZoomOut } from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { EQ_DECRAMP_MODES, EQ_GLOBAL_MODES } from "@/dsp/eqMath";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { QualityNote } from "./SoundQualityCard";

const DB_RANGES = [1, 3, 6, 12, 18, 24, 36, 48] as const;

/**
 * EQ fejléc-vezérlők a színpad felett (F-029 és F-030).
 */
export function EqHeaderControls() {
  const lang = useAppStore((s) => s.lang);
  const offline = useAppStore((s) => s.connectionPhase !== "connected");
  const eqOn = useDspStore((s) => s.modules.eq);
  const eqMode = useDspStore((s) => s.eqMode);
  const decramp = useDspStore((s) => s.decramp);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const eqActiveChannel = useDspStore((s) => s.eqActiveChannel);
  const showEqCurve = useDspStore((s) => s.showEqCurve);
  const showDelay = useDspStore((s) => s.showDelay);
  const showPhase = useDspStore((s) => s.showPhase);
  const eqDbRange = useDspStore((s) => s.eqDbRange);
  const eqAutoFit = useDspStore((s) => s.eqAutoFit);
  const eqZoomX = useDspStore((s) => s.eqZoomX);
  const eqExpanded = useDspStore((s) => s.eqExpanded);
  const fitEqView = useDspStore((s) => s.fitEqView);

  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setEqMode = useDspStore((s) => s.setEqMode);
  const setDecramp = useDspStore((s) => s.setDecramp);
  const setEqSplit = useDspStore((s) => s.setEqSplit);
  const setEqActiveChannel = useDspStore((s) => s.setEqActiveChannel);
  const setEqGraphOption = useDspStore((s) => s.setEqGraphOption);

  const [mergeConfirmOpen, setMergeConfirmOpen] = useState(false);

  const t = (key: string) => translate(lang, key);

  // „Igazít”: a teljes látható görbe (preamppal, külön B/J-nél mindkét csatorna) és a sávpontok férjenek el
  const handleFitY = () => fitEqView();
  const isPresetRange = DB_RANGES.some((r) => Math.abs(r - eqDbRange) < 0.01);

  const handleResetView = () => {
    setEqGraphOption({
      eqZoomX: 1,
      eqPanCenterLog: 0.5 * (Math.log10(20) + Math.log10(20000)),
      eqDbRange: 12,
      eqDbCenter: 0,
      eqAutoFit: true,
    });
  };

  return (
    <div className="flex flex-col gap-1.5 w-full" data-testid="eq-header-controls">
      {/* 1. sor (F-029): EQ BE/KI, EQ Mód, Decramp, Görbe-kapcsolók */}
      <div className="flex items-center gap-2 flex-wrap">
        <button
          type="button"
          role="switch"
          aria-checked={eqOn}
          disabled={offline}
          aria-disabled={offline || undefined}
          className="aq-led-switch"
          onClick={() => setModuleEnabled("eq", !eqOn)}
          data-testid="btn-eq-header-toggle"
        >
          <span className="aq-led-dot" aria-hidden="true" />
          <span>{eqOn ? t("eq.bypassOn") : t("eq.bypassOff")}</span>
        </button>

        <label className="flex items-center gap-1.5 text-[12px] text-ink-muted">
          <span>{t("strip.eqMode")}</span>
          <select
            className="aq-select"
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
        <QualityNote id="eq" />

        <label
          className="flex items-center gap-1.5 text-[12px] text-ink-muted"
          title={t("strip.decrampTitle")}
        >
          <span>{t("eq.decramp")}</span>
          <select
            className="aq-select"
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

        <div className="aq-eqbtns ms-auto">
          <button
            type="button"
            className={`aq-btn ${showEqCurve ? "aq-btn-primary" : ""}`}
            aria-pressed={showEqCurve}
            title={t("eq.curveTitle")}
            onClick={() => setEqGraphOption({ showEqCurve: !showEqCurve })}
            data-testid="btn-toggle-eq-curve"
          >
            {t("eq.curveBtn")}
          </button>
          <button
            type="button"
            className={`aq-btn ${showDelay ? "aq-btn-primary" : ""}`}
            aria-pressed={showDelay}
            title={t("eq.delayTitle")}
            onClick={() => setEqGraphOption({ showDelay: !showDelay })}
            data-testid="btn-toggle-delay"
          >
            {t("eq.delayBtn")}
          </button>
          <button
            type="button"
            className={`aq-btn ${showPhase ? "aq-btn-primary" : ""}`}
            aria-pressed={showPhase}
            title={t("eq.phaseTitle")}
            onClick={() => setEqGraphOption({ showPhase: !showPhase })}
            data-testid="btn-toggle-phase"
          >
            {t("eq.phaseBtn")}
          </button>
        </div>
      </div>

      {/* 2. sor (F-030): dB skála, Igazít, Auto-igazít, Split B/J, X-Zoom, Reset, Magasság */}
      <div className="flex items-center gap-2 flex-wrap">
        <label className="flex items-center gap-1.5 text-[12px] text-ink-muted">
          <span>±dB</span>
          <select
            className="aq-select font-mono tabular-nums"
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
            {/* Igazításkor (vagy görgetéses nagyításkor) a tartomány nem lépcsős: ezt egyedi sorként mutatjuk (4.x) */}
            {!isPresetRange && (
              <option value="custom" data-testid="opt-eq-db-custom">
                ±{eqDbRange < 10 ? eqDbRange.toFixed(1) : Math.round(eqDbRange)} dB
              </option>
            )}
          </select>
        </label>

        <button type="button" className="aq-btn min-w-[84px]" onClick={handleFitY} data-testid="btn-eq-fit-y" title={t("zoom.fitTitle")}>
          {t("zoom.fit")}
        </button>

        <button
          type="button"
          className={`aq-btn min-w-[84px] ${eqAutoFit ? "aq-btn-primary" : ""}`}
          aria-pressed={eqAutoFit}
          title={t("zoom.autoTitle")}
          onClick={() => setEqGraphOption({ eqAutoFit: !eqAutoFit })}
          data-testid="btn-eq-autofit"
        >
          {t("zoom.auto")}
        </button>

        {/* Split B/J csatornaváltó */}
        <button
          type="button"
          className={`aq-btn min-w-[84px] ${eqSplit ? "aq-btn-primary" : ""}`}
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

        {/* Frekvencia Zoom (1.0x – 5.0x) */}
        <div className="flex items-center gap-1 ms-auto">
          <button
            type="button"
            className="aq-btn"
            aria-label={t("zoom.out")}
            title={t("zoom.out")}
            onClick={() => setEqGraphOption({ eqZoomX: Math.max(1, Number((eqZoomX - 0.25).toFixed(2))) })}
          >
            <ZoomOut size={13} aria-hidden="true" />
          </button>
          <input
            type="range"
            min={1}
            max={5}
            step={0.1}
            value={eqZoomX}
            onChange={(e) => setEqGraphOption({ eqZoomX: Number(e.target.value) })}
            className="aq-range w-[72px]"
            aria-label={t("zoom.sliderTitle")}
            title={t("zoom.sliderTitle")}
          />
          <button
            type="button"
            className="aq-btn"
            aria-label={t("zoom.in")}
            title={t("zoom.in")}
            onClick={() => setEqGraphOption({ eqZoomX: Math.min(5, Number((eqZoomX + 0.25).toFixed(2))) })}
          >
            <ZoomIn size={13} aria-hidden="true" />
          </button>
          <span className="font-mono text-[11px] text-ink-muted tabular-nums min-w-[36px] text-end">
            {eqZoomX.toFixed(1)}×
          </span>
          <button
            type="button"
            className="aq-btn"
            aria-label={t("zoom.reset")}
            title={t("zoom.reset")}
            onClick={handleResetView}
          >
            <RotateCcw size={13} aria-hidden="true" />
          </button>
          <button
            type="button"
            className="aq-btn"
            aria-label={eqExpanded ? t("zoom.expandNormal") : t("zoom.expandBig")}
            title={eqExpanded ? t("zoom.expandNormal") : t("zoom.expandBig")}
            aria-pressed={eqExpanded}
            onClick={() => setEqGraphOption({ eqExpanded: !eqExpanded })}
          >
            {eqExpanded ? <Minimize2 size={13} aria-hidden="true" /> : <Maximize2 size={13} aria-hidden="true" />}
          </button>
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
