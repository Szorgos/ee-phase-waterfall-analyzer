import {
  ModulePanelHeader,
  ParamGroup,
  ParamSelect,
  ParamSlider,
  ParamToggle,
  stripInlineHtml,
} from "@/components/ParamControls";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_LIMITER, useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { formatKhzLabel } from "@/utils/loadAdvisor";
import { QualityNote } from "../SoundQualityCard";
import { LIM_OVS_LABELS } from "./moduleModeLabels";

const LIM_MODES = [
  "Herm Thin", "Herm Wide", "Herm Tail", "Herm Duck",
  "Exp Thin", "Exp Wide", "Exp Tail", "Exp Duck",
  "Line Thin", "Line Wide", "Line Tail", "Line Duck",
].map((label, value) => ({ value, label }));

const LIM_OVS = LIM_OVS_LABELS.map((label, value) => ({ value, label }));

/** A True Peak módok helye a LIM_OVS listában (a motorban OVS_TRUE_PEAK_16BIT / OVS_TRUE_PEAK_24BIT). */
const LIM_OVS_TRUE_PEAK_FIRST = 21;
/**
 * True Peak módban a motor ettől a mintavételtől nem túlmintavételez: `src/ee_dsp_lsp.cpp`, a `true_peak_modes`
 * tábla utolsó sora (`{ 176400, { OM_NONE, OM_NONE } }`), amelyet a `get_oversampling_mode` a lánc rátája szerint választ.
 */
const TRUE_PEAK_NO_OVERSAMPLING_HZ = 176400;

const LIM_DITHER = [
  "None", "7bit", "8bit", "11bit", "12bit", "15bit", "16bit", "23bit", "24bit",
].map((label, value) => ({ value, label }));

/**
 * Limiter & True Peak paraméterpanel (F-036): 16 paraméter, 340 px-en is olvasható csoportokban.
 */
export function LimiterPanel() {
  const lang = useAppStore((s) => s.lang);
  const enabled = useDspStore((s) => s.modules.limiter);
  const lim = useDspStore((s) => s.limiter);
  const qualityTier = useDspStore((s) => s.quality?.tier);
  const osEnabled = useDspStore((s) => s.modules.outstage);
  const osDither = useDspStore((s) => s.outstage.dither);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setLimiter = useDspStore((s) => s.setLimiter);
  // A lánc futó rátája (a motor status.sr mezője)
  const chainRate = useSystemStore((s) => s.lastStatus?.sr ?? 0);

  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);
  const truePeakOff =
    lim.oversampling >= LIM_OVS_TRUE_PEAK_FIRST && chainRate >= TRUE_PEAK_NO_OVERSAMPLING_HZ;

  return (
    <section className="flex flex-col gap-3" data-testid="panel-limiter">
      <ModulePanelHeader
        title={t("lim.title")}
        enabled={enabled}
        onToggle={(next) => setModuleEnabled("limiter", next)}
        testIdPrefix="lim"
      />

      <div
        className="flex items-center justify-between text-[11px] rounded-sm border border-border bg-surface-2 px-2 py-1"
        title={t("lim.ovsTitle")}
      >
        <span className="text-ink-muted">{t("lim.ovsLabel")}</span>
        <span className="font-mono font-semibold text-accent-text">
          {LIM_OVS[lim.oversampling]?.label ?? "True Peak/24 bit"}
        </span>
      </div>

      {truePeakOff && (
        <p
          className="m-0 text-[11px] leading-relaxed text-accent-text"
          role="status"
          data-testid="lim-true-peak-off"
        >
          {t("lim.truePeakOff", {
            rate: formatKhzLabel(chainRate),
            limit: formatKhzLabel(TRUE_PEAK_NO_OVERSAMPLING_HZ),
          })}
        </p>
      )}

      <p className="m-0 text-[11px] leading-relaxed text-ink-muted">
        {stripInlineHtml(t("lim.desc"))}
      </p>

      {/* 1. Alap dinamika */}
      <ParamGroup title={t("lim.thresholdMark")} defaultOpen>
        <ParamSlider
          label={t("ctl.limThreshold")}
          value={lim.threshold}
          def={DEFAULT_LIMITER.threshold}
          min={-48}
          max={0}
          step={0.1}
          unit="dB"
          onChange={(threshold) => setLimiter({ threshold })}
          testId="input-lim-threshold"
        />
        <ParamSlider
          label={t("ctl.limLookahead")}
          value={lim.lookahead}
          def={DEFAULT_LIMITER.lookahead}
          min={0.1}
          max={20}
          step={0.01}
          unit="ms"
          onChange={(lookahead) => setLimiter({ lookahead })}
          testId="input-lim-lookahead"
        />
        <ParamSlider
          label={t("ctl.limAttack")}
          value={lim.attack}
          def={DEFAULT_LIMITER.attack}
          min={0.25}
          max={20}
          step={0.01}
          unit="ms"
          onChange={(attack) => setLimiter({ attack })}
          testId="input-lim-attack"
        />
        <ParamSlider
          label={t("ctl.limRelease")}
          value={lim.release}
          def={DEFAULT_LIMITER.release}
          min={0.25}
          max={20}
          step={0.01}
          unit="ms"
          onChange={(release) => setLimiter({ release })}
          testId="input-lim-release"
        />
        <ParamSlider
          label={t("ctl.limLink")}
          value={lim.stereoLink}
          def={DEFAULT_LIMITER.stereoLink}
          min={0}
          max={100}
          step={1}
          unit="%"
          onChange={(stereoLink) => setLimiter({ stereoLink })}
          testId="input-lim-link"
        />
      </ParamGroup>

      {/* 2. Mód, túlmintavételezés és szintek */}
      <ParamGroup title={t("ctl.limMode")} defaultOpen>
        <ParamSelect
          label={t("ctl.limMode")}
          value={lim.mode}
          options={LIM_MODES}
          onChange={(mode) => setLimiter({ mode })}
          testId="select-lim-mode"
        />
        <ParamSelect
          label={t("ctl.limOvs")}
          value={lim.oversampling}
          options={LIM_OVS}
          onChange={(oversampling) => setLimiter({ oversampling })}
          testId="select-lim-ovs"
        />
        {LIM_OVS_LABELS[lim.oversampling]?.startsWith("Full") && (
          <p className="m-0 text-[11px] leading-snug text-ink-subtle" data-testid="lim-full-overshoot">
            {t("lim.fullOvershoot")}
          </p>
        )}
        <QualityNote id="limiter" />
        <ParamSelect
          label="Dither"
          value={lim.dither}
          options={LIM_DITHER}
          onChange={(dither) => setLimiter({ dither })}
          testId="select-lim-dither"
        />
        {qualityTier === "best" && osEnabled && osDither !== 0 && lim.dither !== 0 && (
          <p className="m-0 text-[11px] leading-relaxed text-accent-text" data-testid="lim-best-dither-note">
            {t("lim.bestDitherNote")}
          </p>
        )}
        <ParamToggle
          label="Gain Boost"
          checked={lim.boost}
          onChange={(boost) => setLimiter({ boost })}
          testId="toggle-lim-boost"
        />
        <ParamSlider
          label={t("ctl.inGain")}
          value={lim.inputGain}
          def={DEFAULT_LIMITER.inputGain}
          min={-36}
          max={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(inputGain) => setLimiter({ inputGain })}
          testId="input-lim-ingain"
        />
        <ParamSlider
          label={t("ctl.outGain")}
          value={lim.outputGain}
          def={DEFAULT_LIMITER.outputGain}
          min={-36}
          max={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(outputGain) => setLimiter({ outputGain })}
          testId="input-lim-outgain"
        />
      </ParamGroup>

      {/* 3. ALR (feltételesen megjelenő 4 paraméter) */}
      <ParamGroup title="ALR" defaultOpen>
        <ParamToggle
          label={t("ctl.limAlr")}
          checked={lim.alr}
          onChange={(alr) => setLimiter({ alr })}
          testId="toggle-lim-alr"
        />
        {lim.alr && (
          <>
            <ParamSlider
              label={t("ctl.limAlrAttack")}
              value={lim.alrAttack}
              def={DEFAULT_LIMITER.alrAttack}
              min={0.1}
              max={200}
              step={0.1}
              unit="ms"
              onChange={(alrAttack) => setLimiter({ alrAttack })}
              testId="input-lim-alr-attack"
            />
            <ParamSlider
              label={t("ctl.limAlrRelease")}
              value={lim.alrRelease}
              def={DEFAULT_LIMITER.alrRelease}
              min={10}
              max={1000}
              step={1}
              unit="ms"
              onChange={(alrRelease) => setLimiter({ alrRelease })}
              testId="input-lim-alr-release"
            />
            <ParamSlider
              label="ALR knee"
              value={lim.alrKnee}
              def={DEFAULT_LIMITER.alrKnee}
              min={-12}
              max={12}
              step={0.1}
              unit="dB"
              sign
              onChange={(alrKnee) => setLimiter({ alrKnee })}
              testId="input-lim-alr-knee"
            />
            <ParamSlider
              label={t("ctl.limAlrKneeSmooth")}
              value={lim.alrKneeSmooth}
              def={DEFAULT_LIMITER.alrKneeSmooth}
              min={-48}
              max={0}
              step={0.1}
              unit="dB"
              onChange={(alrKneeSmooth) => setLimiter({ alrKneeSmooth })}
              testId="input-lim-alr-smooth"
            />
          </>
        )}
      </ParamGroup>
    </section>
  );
}
