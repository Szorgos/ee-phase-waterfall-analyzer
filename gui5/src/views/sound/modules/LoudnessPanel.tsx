import {
  ModulePanelHeader,
  ParamSelect,
  ParamSlider,
  ParamToggle,
} from "@/components/ParamControls";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_LOUDNESS, useDspStore } from "@/store/dspStore";
import { QualityNote } from "../SoundQualityCard";
import { LOUD_MODE_KEYS } from "./moduleModeLabels";

const LOUD_STD_KEYS = [
  "loud.stdFlat",
  "loud.stdIso2003",
  "loud.stdFletcher",
  "loud.stdRobinson",
  "loud.stdIso2023",
] as const;


const LOUD_APPROX_KEYS = [
  "loud.approx16",
  "loud.approx24",
  "loud.approx32",
  "loud.approx48",
  "loud.approx64",
] as const;

/**
 * Loudness paraméterpanel (F-037): A/B + 8 paraméter (approx csak IIR módban, hclipRange csak hclip=true esetén).
 */
export function LoudnessPanel() {
  const lang = useAppStore((s) => s.lang);
  const enabled = useDspStore((s) => s.modules.loudness);
  const compare = useDspStore((s) => s.ab.loudness);
  const loud = useDspStore((s) => s.loudness);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setModuleCompare = useDspStore((s) => s.setModuleCompare);
  const setLoudness = useDspStore((s) => s.setLoudness);

  const t = (key: string) => translate(lang, key);

  return (
    <section className="flex flex-col gap-3" data-testid="panel-loudness">
      <ModulePanelHeader
        title="Loudness"
        enabled={enabled}
        onToggle={(next) => setModuleEnabled("loudness", next)}
        compare={compare}
        onCompareChange={(orig) => setModuleCompare("loudness", orig)}
        testIdPrefix="loud"
      />

      <div className="flex flex-col gap-2.5 e2-mod-params">
        <ParamSlider
          label={t("ctl.loudVolume")}
          value={loud.volume}
          def={DEFAULT_LOUDNESS.volume}
          min={-83}
          max={7}
          step={0.1}
          unit="dB"
          sign
          onChange={(volume) => setLoudness({ volume })}
          testId="input-loud-volume"
        />
        <ParamSelect
          label={t("ctl.loudStd")}
          value={loud.std}
          options={LOUD_STD_KEYS.map((k, value) => ({ value, label: t(k) }))}
          onChange={(std) => setLoudness({ std })}
          testId="select-loud-std"
        />
        <ParamSelect
          label={t("ctl.loudMode")}
          value={loud.mode}
          options={LOUD_MODE_KEYS.map((k, value) => ({ value, label: t(k) }))}
          onChange={(mode) => setLoudness({ mode })}
          testId="select-loud-mode"
        />
        {loud.mode === 0 && (
          // A motor 176,4 kHz-től FFT 512-t futtat az IIR helyett (Loudness::effectiveMode, kIirRateLimit).
          <p
            className="m-0 text-[11px] leading-relaxed text-ink-muted"
            data-testid="loud-iir-high-rate"
          >
            {t("loud.iirHighRate")}
          </p>
        )}
        <QualityNote id="loudness" />
        {loud.mode === 0 && (
          <ParamSelect
            label={t("ctl.loudApprox")}
            value={loud.approx}
            options={LOUD_APPROX_KEYS.map((k, value) => ({ value, label: t(k) }))}
            onChange={(approx) => setLoudness({ approx })}
            testId="select-loud-approx"
          />
        )}
        <ParamToggle
          label={t("ctl.loudHclip")}
          checked={loud.hclip}
          onChange={(hclip) => setLoudness({ hclip })}
          testId="toggle-loud-hclip"
        />
        {loud.hclip && (
          <ParamSlider
            label={t("ctl.loudHclipRange")}
            value={loud.hclipRange}
            def={DEFAULT_LOUDNESS.hclipRange}
            min={0}
            max={24}
            step={0.1}
            unit="dB"
            onChange={(hclipRange) => setLoudness({ hclipRange })}
            testId="input-loud-hcliprange"
          />
        )}
        <ParamSlider
          label={t("ctl.inGain")}
          value={loud.inputGain}
          def={DEFAULT_LOUDNESS.inputGain}
          min={-36}
          max={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(inputGain) => setLoudness({ inputGain })}
          testId="input-loud-ingain"
        />
        <ParamSlider
          label={t("ctl.outGain")}
          value={loud.outputGain}
          def={DEFAULT_LOUDNESS.outputGain}
          min={-36}
          max={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(outputGain) => setLoudness({ outputGain })}
          testId="input-loud-outgain"
        />
      </div>
    </section>
  );
}
