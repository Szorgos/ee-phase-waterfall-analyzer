import { ModulePanelHeader, ParamSlider } from "@/components/ParamControls";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_AUTOGAIN, useDspStore } from "@/store/dspStore";

/**
 * Autogain paraméterpanel (F-041): célhangosság + legnagyobb korrekció.
 */
export function AutogainPanel() {
  const lang = useAppStore((s) => s.lang);
  const enabled = useDspStore((s) => s.modules.autogain);
  const agc = useDspStore((s) => s.autogain);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setAutogain = useDspStore((s) => s.setAutogain);

  const t = (key: string) => translate(lang, key);

  return (
    <section className="flex flex-col gap-3" data-testid="panel-autogain">
      <ModulePanelHeader
        title={t("agc.title")}
        enabled={enabled}
        onToggle={(next) => setModuleEnabled("autogain", next)}
        testIdPrefix="agc"
      />

      <p className="m-0 text-[11px] leading-relaxed text-ink-muted">{t("agc.desc")}</p>

      <div className="flex flex-col gap-2.5 e2-mod-params">
        <ParamSlider
          label={t("agc.target")}
          value={agc.target}
          def={DEFAULT_AUTOGAIN.target}
          min={-30}
          max={-6}
          step={0.5}
          unit="LUFS"
          hint={t("agc.targetHint")}
          onChange={(target) => setAutogain({ target })}
          testId="input-agc-target"
        />
        <ParamSlider
          label={t("agc.maxGain")}
          value={agc.maxGain}
          def={DEFAULT_AUTOGAIN.maxGain}
          min={0.5}
          max={12}
          step={0.5}
          unit="dB"
          hint={t("agc.maxGainHint")}
          onChange={(maxGain) => setAutogain({ maxGain })}
          testId="input-agc-maxgain"
        />
      </div>
    </section>
  );
}
