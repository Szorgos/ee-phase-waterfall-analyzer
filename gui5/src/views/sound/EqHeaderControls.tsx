import { useRef, useState, type ReactNode } from "react";
import { Popover } from "@base-ui/react/popover";
import { ChevronDown, Eye, Maximize2, Minimize2, RotateCcw, SlidersHorizontal, Tags, ZoomIn, ZoomOut } from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { EQ_DECRAMP_MODES, EQ_GLOBAL_MODES } from "@/dsp/eqMath";
import { EQ_ZOOM_MAX } from "@/dsp/eqView";
import { FREQ_RANGE_OPTIONS, type FreqRangeId } from "@/dsp/freqAxis";
import { translate } from "@/i18n";
import { sliderReset } from "@/components/sliderReset";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_EQ_ZOOM, useDspStore } from "@/store/dspStore";
import { QualityNote } from "./SoundQualityCard";
import { useEqCurveSwitch } from "./CurveSwitches";
import { useEqChartRange } from "./useEqChartRange";
import { EqTargetPopover } from "./EqTargetPopover";
import { ListenSwitch } from "./ListenSwitch";
import { PreampControl } from "./PreampControl";
import { useHeaderFit } from "./useHeaderFit";

const DB_RANGES = [1, 3, 6, 12, 18, 24, 36, 48] as const;

const RANGE_I18N: Readonly<Record<FreqRangeId, string>> = {
  "1-24k": "zoom.range1_24k",
  "20-20k": "zoom.range20_20k",
  "0-24k": "zoom.range0_24k",
};

/** A gombfeliratból a zárójeles egység és a záró kettőspont nélkül marad a név („Fázis (°)” → „Fázis”). */
export function plainLabel(text: string): string {
  return text.replace(/\s*\([^)]*\)\s*/g, " ").replace(/[:：]\s*$/, "").trim();
}

/** Egy menüsor: bal oldalon a felirat, jobb oldalon a vezérlő. */
function MenuRow({ label, title, children }: { label: string; title?: string; children: ReactNode }) {
  return (
    <div className="aq-eq-menu-row" title={title}>
      <span className="aq-eq-menu-label">{label}</span>
      <div className="aq-eq-menu-ctl">{children}</div>
    </div>
  );
}

/**
 * Egysoros EQ-vászonfejléc (G3b, asztali újradizájn, A terv):
 * - a sorban az áll, amit gyakran állítunk: Equalizer BE/KI, EQ mód, Preamp (kis érték, − / +, Auto; lásd
 *   PreampControl), külön bal / jobb szerkesztésnél a csatornaválasztó, jobbra a „Sávok” kapcsoló;
 * - „További beállítások” menü: ami a mód mellé tartozik (mély sávok, Decramp, Külön B / J);
 * - „Nézet” menü: ami csak a grafikont állítja (görbék, dB skála, Igazít, Auto, cél, tartomány, nagyítás, Reset,
 *   nagy nézet).
 * A menü gombja kiírja a mostani állást, ha az eltér az alaptól, hogy ne vesszen el szem elől. A két menü tartalma
 * zárva is a dokumentumban marad (keepMounted), így minden vezérlő azonosítója megvan; billentyűzettel a gombról
 * Enterrel nyílik, Tabbal járható be, Esc zárja.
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
  const eqCurve = useEqCurveSwitch();
  const showDelay = useDspStore((s) => s.showDelay);
  const showPhase = useDspStore((s) => s.showPhase);
  const eqDbRange = useDspStore((s) => s.eqDbRange);
  const eqAutoFit = useDspStore((s) => s.eqAutoFit);
  const eqFitAttn = useDspStore((s) => s.eqFitAttn);
  const eqZoomX = useDspStore((s) => s.eqZoomX);
  // A választó a tényleges tengelyt mutatja, hogy az 1–24k kiválasztása is hasson
  const chartRange = useEqChartRange();
  const showBandLabelsEq = useDspStore((s) => s.showBandLabelsEq);
  const eqExpanded = useDspStore((s) => s.eqExpanded);

  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setEqMode = useDspStore((s) => s.setEqMode);
  const setEqLowBands = useDspStore((s) => s.setEqLowBands);
  const setDecramp = useDspStore((s) => s.setDecramp);
  const setEqSplit = useDspStore((s) => s.setEqSplit);
  const setEqActiveChannel = useDspStore((s) => s.setEqActiveChannel);
  const setEqGraphOption = useDspStore((s) => s.setEqGraphOption);
  const setEqFreqRange = useDspStore((s) => s.setEqFreqRange);
  const setShowBandLabelsEq = useDspStore((s) => s.setShowBandLabelsEq);
  const fitEqView = useDspStore((s) => s.fitEqView);

  const [mergeConfirmOpen, setMergeConfirmOpen] = useState(false);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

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

  // A menügombok felirata: az alaptól eltérő állás látszik a gombon
  const lowBandsShown = eqLowBands !== null && (eqMode === 1 || eqMode === 2);
  const decrampLabel = EQ_DECRAMP_MODES.find((m) => m.value === decramp)?.label ?? String(decramp);
  const moreState: string[] = [];
  if (decramp !== 0) moreState.push(`${plainLabel(t("eq.decramp"))} ${decrampLabel}`);
  if (eqSplit) moreState.push(t("eq.splitBtn"));
  const viewState: string[] = [];
  if (showDelay) viewState.push(plainLabel(t("eq.delayBtn")));
  if (showPhase) viewState.push(plainLabel(t("eq.phaseBtn")));
  if (Math.abs(eqZoomX - 1) > 0.01) viewState.push(`${eqZoomX.toFixed(1)}×`);
  if (eqExpanded) viewState.push(t("eq.viewBig"));
  const menuLabel = (name: string, state: string[]) =>
    state.length > 0 ? t("eq.menuState", { name, state: state.join(", ") }) : name;
  // P1: ha a „További beállítások” gombon csak a „Külön B / J” állás áll, az a sorban lévő csatornaválasztóból is
  // látszik; szűk fejlécben ez a toldat elmaradhat (CSS), hogy a fejléc egy sorban maradjon. A szöveg ugyanaz marad.
  const moreName = t("eq.moreMenu");
  const moreLabel = menuLabel(moreName, moreState);
  const moreSplitOnly = eqSplit && moreState.length === 1 && moreLabel.startsWith(moreName);

  const viewLabel = menuLabel(t("eq.viewMenu"), viewState);
  const chipLabel = eqOn ? t("eq.bypassOn") : t("eq.bypassOff");
  // „EQ: KI (Bypass)”: a zárójeles rész a legszűkebb fejlécben elmarad (CSS), a hozzáférhető névben megvan
  const chipNote = /\s*[（(][^（(]*$/.exec(chipLabel)?.[0] ?? "";
  const headerRef = useRef<HTMLDivElement | null>(null);
  useHeaderFit(headerRef, [lang, chipLabel, moreLabel, viewLabel, eqSplit, eqMode].join("|"));

  return (
    <div ref={headerRef} className="aq-eq-header" data-split={eqSplit || undefined} data-testid="eq-header-controls">
      <div className="aq-eq-header-row1">
        <div className="aq-eq-header-main">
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
            <span>
              {chipLabel.slice(0, chipLabel.length - chipNote.length)}
              {chipNote && <span className="aq-eq-tight-2">{chipNote}</span>}
            </span>
          </button>

          <select
            className="aq-select aq-eq-ctl-sm"
            disabled={offline}
            aria-disabled={offline || undefined}
            value={eqMode}
            onChange={(e) => setEqMode(Number(e.target.value))}
            aria-label={plainLabel(t("strip.eqMode"))}
            title={plainLabel(t("strip.eqMode"))}
            data-testid="select-eq-mode"
          >
            {EQ_GLOBAL_MODES.map((m) => (
              <option key={m.value} value={m.value}>
                {m.label}
              </option>
            ))}
          </select>

          <PreampControl />

          {/* Külön bal / jobb szerkesztésnél a csatornaválasztó a sorban marad: szerkesztés közben folyton kell */}
          {eqSplit && (
            <div className="aq-seg aq-eq-ch-seg" role="group" aria-label={t("eq.splitActive")}>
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
          {/* P1: a „Hallod: Feldolgozott / Eredeti” váltó az EQ-fejléc sorában (a tulajdonos kérése) */}
          <ListenSwitch place="eq-header" />
          <QualityNote id="eq" />
        </div>

        <div className="aq-eq-header-menus">
          {/* „További beállítások”: ami a mód mellé tartozik */}
          <Popover.Root>
            <Popover.Trigger
              className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-menu-btn"
              data-on={moreState.length > 0 ? "true" : undefined}
              title={moreLabel}
              data-testid="btn-eq-more-menu"
            >
              <SlidersHorizontal size={14} className="aq-eq-tight-icon-2" aria-hidden="true" />
              <span className="truncate aq-eq-tight-2">
                {moreSplitOnly ? (
                  <>
                    {moreName}
                    <span className="aq-eq-menu-state-split">{moreLabel.slice(moreName.length)}</span>
                  </>
                ) : (
                  moreLabel
                )}
              </span>
              <ChevronDown size={13} aria-hidden="true" />
            </Popover.Trigger>
            <Popover.Portal keepMounted>
              <Popover.Positioner className="aq-popover-positioner" sideOffset={6} align="end">
                <Popover.Popup className="aq-popover-panel aq-eq-menu" aria-label={t("eq.moreMenu")} data-testid="eq-more-menu">
                  {/* Csak FIR és FFT módban van hatása; régebbi motornál (null) nem látszik */}
                  {lowBandsShown && (
                    <MenuRow
                      label={plainLabel(t("eq.lowBands"))}
                      title={`${t("eq.lowBandsExactHelp")}\n\n${t("eq.lowBandsLinearHelp")}`}
                    >
                      <select
                        className="aq-select aq-eq-ctl-sm"
                        disabled={offline}
                        aria-disabled={offline || undefined}
                        value={eqLowBands ?? 0}
                        onChange={(e) => setEqLowBands(e.target.value === "1" ? 1 : 0)}
                        aria-label={plainLabel(t("eq.lowBands"))}
                        data-testid="select-eq-low-bands"
                      >
                        <option value={0} title={t("eq.lowBandsExactHelp")}>
                          {t("eq.lowBandsExact")}
                        </option>
                        <option value={1} title={t("eq.lowBandsLinearHelp")}>
                          {t("eq.lowBandsLinear")}
                        </option>
                      </select>
                    </MenuRow>
                  )}
                  <MenuRow label={plainLabel(t("eq.decramp"))} title={t("strip.decrampTitle")}>
                    <select
                      className="aq-select aq-eq-ctl-sm"
                      disabled={offline}
                      aria-disabled={offline || undefined}
                      value={decramp}
                      onChange={(e) => setDecramp(Number(e.target.value))}
                      aria-label={plainLabel(t("eq.decramp"))}
                      data-testid="select-decramp"
                    >
                      {EQ_DECRAMP_MODES.map((m) => (
                        <option key={m.value} value={m.value}>
                          {m.label}
                        </option>
                      ))}
                    </select>
                  </MenuRow>
                  {/* G3c: a sor felirata a tényleges állapot, a gomb a művelet; nincs lenyomott (kiemelt) állás, hogy az
                      „Összekapcsolás” ne látsszék már összekapcsoltnak */}
                  <MenuRow
                    label={eqSplit ? t("eq.tableSplitState") : t("eq.tableLinkedState")}
                    title={eqSplit ? t("eq.mergeTitle") : t("eq.splitToggleTitle")}
                  >
                    <button
                      type="button"
                      className="aq-btn aq-eq-ctl-sm"
                      disabled={offline}
                      aria-disabled={offline || undefined}
                      title={eqSplit ? t("eq.mergeTitle") : t("eq.splitToggleTitle")}
                      onClick={() => {
                        if (eqSplit) setMergeConfirmOpen(true);
                        else setEqSplit(true);
                      }}
                      data-testid="btn-eq-split"
                    >
                      {eqSplit ? t("eq.mergeBtnDots") : t("eq.splitBtn")}
                    </button>
                  </MenuRow>
                </Popover.Popup>
              </Popover.Positioner>
            </Popover.Portal>
          </Popover.Root>

          {/* „Nézet”: ami csak a grafikont állítja (a hangra nincs hatással) */}
          <Popover.Root>
            <Popover.Trigger
              className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-menu-btn"
              data-on={viewState.length > 0 ? "true" : undefined}
              data-attn={eqFitAttn ? "true" : undefined}
              title={eqFitAttn ? t("zoom.fitAttnTitle") : viewLabel}
              data-testid="btn-eq-view-menu"
            >
              <Eye size={14} className="aq-eq-tight-icon-3" aria-hidden="true" />
              <span className="truncate aq-eq-tight-3">{viewLabel}</span>
              <ChevronDown size={13} aria-hidden="true" />
            </Popover.Trigger>
            <Popover.Portal keepMounted>
              <Popover.Positioner className="aq-popover-positioner" sideOffset={6} align="end">
                <Popover.Popup className="aq-popover-panel aq-eq-menu" aria-label={t("eq.viewMenu")} data-testid="eq-view-menu">
                  <MenuRow label={t("eq.viewCurves")}>
                    <div className="aq-eqbtns">
                      <button
                        type="button"
                        className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-tool"
                        aria-pressed={eqCurve.shown}
                        title={t("eq.curveTitle")}
                        onClick={eqCurve.toggle}
                        data-testid="btn-toggle-eq-curve"
                      >
                        {t("eq.curveBtn")}
                      </button>
                      <button
                        type="button"
                        className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-tool"
                        aria-pressed={showDelay}
                        title={t("eq.delayTitle")}
                        onClick={() => setEqGraphOption({ showDelay: !showDelay })}
                        data-testid="btn-toggle-delay"
                      >
                        {t("eq.delayBtn")}
                      </button>
                      <button
                        type="button"
                        className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-tool"
                        aria-pressed={showPhase}
                        title={t("eq.phaseTitle")}
                        onClick={() => setEqGraphOption({ showPhase: !showPhase })}
                        data-testid="btn-toggle-phase"
                      >
                        {t("eq.phaseBtn")}
                      </button>
                    </div>
                  </MenuRow>

                  <MenuRow label={plainLabel(t("zoom.dbScale"))}>
                    <select
                      className="aq-select aq-eq-ctl-sm font-mono tabular-nums"
                      value={isPresetRange ? String(DB_RANGES.find((r) => Math.abs(r - eqDbRange) < 0.01)) : "custom"}
                      onChange={(e) => {
                        if (e.target.value === "custom") return;
                        setEqGraphOption({ eqDbRange: Number(e.target.value), eqAutoFit: false });
                      }}
                      aria-label={plainLabel(t("zoom.dbScale"))}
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
                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-tool aq-eq-fit-btn"
                      onClick={handleFitY}
                      data-testid="btn-eq-fit-y"
                      data-attn={eqFitAttn ? "true" : undefined}
                      title={eqFitAttn ? t("zoom.fitAttnTitle") : t("zoom.fitTitle")}
                    >
                      {t("zoom.fit")}
                    </button>
                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-tool"
                      aria-pressed={eqAutoFit}
                      title={t("zoom.autoTitle")}
                      onClick={() => setEqGraphOption({ eqAutoFit: !eqAutoFit })}
                      data-testid="btn-eq-autofit"
                    >
                      {t("zoom.auto")}
                    </button>
                  </MenuRow>

                  <MenuRow label={t("zoom.freqRange")}>
                    <select
                      className="aq-select aq-eq-ctl-sm aq-eq-freq-select font-mono tabular-nums"
                      value={chartRange}
                      onChange={(e) => setEqFreqRange(e.target.value as FreqRangeId)}
                      aria-label={t("zoom.freqRange")}
                      data-testid="select-eq-freq-range"
                    >
                      {FREQ_RANGE_OPTIONS.map((id) => (
                        <option key={id} value={id}>
                          {t(RANGE_I18N[id])}
                        </option>
                      ))}
                    </select>
                  </MenuRow>

                  <MenuRow label={t("eq.viewZoom")}>
                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-tool aq-eq-icon-btn"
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
                      {...sliderReset(t, `${DEFAULT_EQ_ZOOM.toFixed(1)}×`, () => setEqGraphOption({ eqZoomX: DEFAULT_EQ_ZOOM, eqAutoFit: false }), t("zoom.sliderTitle"))}
                      data-testid="slider-eq-zoom"
                    />
                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-tool aq-eq-icon-btn"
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
                  </MenuRow>

                  <div className="aq-eq-menu-actions">
                    <EqTargetPopover />
                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-tool"
                      title={t("zoom.resetTitle")}
                      onClick={handleResetView}
                      data-testid="btn-eq-zoom-reset"
                    >
                      <RotateCcw size={13} aria-hidden="true" />
                      <span>{t("zoom.reset")}</span>
                    </button>
                    <button
                      type="button"
                      className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-tool"
                      title={eqExpanded ? t("zoom.expandNormal") : t("zoom.expandBig")}
                      aria-pressed={eqExpanded}
                      onClick={() => setEqGraphOption({ eqExpanded: !eqExpanded })}
                      data-testid="btn-eq-expand"
                    >
                      {eqExpanded ? <Minimize2 size={13} aria-hidden="true" /> : <Maximize2 size={13} aria-hidden="true" />}
                      <span>{eqExpanded ? t("eq.viewNormal") : t("eq.viewBig")}</span>
                    </button>
                  </div>
                </Popover.Popup>
              </Popover.Positioner>
            </Popover.Portal>
          </Popover.Root>

          <button
            type="button"
            className="aq-btn aq-btn-ghost aq-eq-ctl-sm aq-eq-tool"
            aria-pressed={showBandLabelsEq}
            title={t("zoom.bandLabelsTitle")}
            onClick={() => setShowBandLabelsEq(!showBandLabelsEq)}
            data-testid="btn-eq-band-labels"
          >
            <Tags size={12} aria-hidden="true" />
            <span className="aq-eq-tight-3">{t("zoom.bandLabels")}</span>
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
