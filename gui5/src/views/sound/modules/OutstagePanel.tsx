import {
  ModulePanelHeader,
  ParamGroup,
  ParamSelect,
  ParamSlider,
  ParamToggle,
  stripInlineHtml,
} from "@/components/ParamControls";
import { isTierDitherOnly } from "@/dsp/outstageNeutral";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_OUTSTAGE, useDspStore } from "@/store/dspStore";
import { QualityNote } from "../SoundQualityCard";

const DITHER_KEYS = ["os.ditherOff", "os.ditherTpdf", "os.ditherShaped"] as const;

/**
 * Csatornák és dither (Outstage) paraméterpanel (F-042): Bal, Jobb, Dither + bitmélység (16|24).
 */
export function OutstagePanel() {
  const lang = useAppStore((s) => s.lang);
  const enabled = useDspStore((s) => s.modules.outstage);
  const os = useDspStore((s) => s.outstage);
  const qualityTier = useDspStore((s) => s.quality?.tier);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setOutstage = useDspStore((s) => s.setOutstage);

  const t = (key: string) => translate(lang, key);
  const tierDitherOnly = isTierDitherOnly(enabled, qualityTier, os);

  return (
    <section className="flex flex-col gap-3" data-testid="panel-outstage">
      <ModulePanelHeader
        title={t("os.title")}
        enabled={enabled}
        onToggle={(next) => setModuleEnabled("outstage", next)}
        testIdPrefix="os"
      />

      <p className="m-0 text-[11px] leading-relaxed text-ink-muted">{t("os.desc")}</p>

      <ParamGroup title={t("os.left")} defaultOpen>
        <ParamSlider
          label={t("ctl.osDelay")}
          value={os.delayL}
          def={DEFAULT_OUTSTAGE.delayL}
          min={0}
          max={50}
          step={0.01}
          unit="ms"
          onChange={(delayL) => setOutstage({ delayL })}
          testId="input-os-delay-l"
        />
        <ParamSlider
          label={t("ctl.osGain")}
          value={os.gainL}
          def={DEFAULT_OUTSTAGE.gainL}
          min={-24}
          max={6}
          step={0.1}
          unit="dB"
          sign
          onChange={(gainL) => setOutstage({ gainL })}
          testId="input-os-gain-l"
        />
        <ParamToggle
          label={t("ctl.osInvert")}
          checked={os.invertL}
          onChange={(invertL) => setOutstage({ invertL })}
          testId="toggle-os-invert-l"
        />
      </ParamGroup>

      <ParamGroup title={t("os.right")} defaultOpen>
        <ParamSlider
          label={t("ctl.osDelay")}
          value={os.delayR}
          def={DEFAULT_OUTSTAGE.delayR}
          min={0}
          max={50}
          step={0.01}
          unit="ms"
          onChange={(delayR) => setOutstage({ delayR })}
          testId="input-os-delay-r"
        />
        <ParamSlider
          label={t("ctl.osGain")}
          value={os.gainR}
          def={DEFAULT_OUTSTAGE.gainR}
          min={-24}
          max={6}
          step={0.1}
          unit="dB"
          sign
          onChange={(gainR) => setOutstage({ gainR })}
          testId="input-os-gain-r"
        />
        <ParamToggle
          label={t("ctl.osInvert")}
          checked={os.invertR}
          onChange={(invertR) => setOutstage({ invertR })}
          testId="toggle-os-invert-r"
        />
      </ParamGroup>

      <ParamGroup title={t("os.ditherTitle")} defaultOpen>
        <ParamSelect
          label={t("ctl.osDither")}
          value={os.dither}
          options={DITHER_KEYS.map((k, value) => ({ value, label: t(k) }))}
          onChange={(dither) => setOutstage({ dither })}
          testId="select-os-dither"
        />
        <QualityNote id="dither" />
        {tierDitherOnly && (
          <p className="m-0 text-[11px] leading-relaxed text-ink-muted" data-testid="os-best-dither-off-note">
            {t("os.bestDitherWhileOff")}
          </p>
        )}
        <ParamSelect
          label={t("ctl.osBits")}
          value={os.bits}
          options={[
            { value: 16, label: "16 bit" },
            { value: 24, label: "24 bit" },
          ]}
          hint={t("ctl.osBitsHint")}
          onChange={(bits) => setOutstage({ bits: bits === 16 ? 16 : 24 })}
          testId="select-os-bits"
        />
        {qualityTier === "best" && (
          <p className="m-0 text-[11px] leading-relaxed text-accent-text" data-testid="os-best-bits-note">
            {t("os.bestBitsNote")}
          </p>
        )}

        <div className="flex flex-col gap-1 text-[11px] leading-snug text-ink-subtle pt-1 border-t border-border">
          <p className="m-0">{t("os.ditherDesc")}</p>
          <p className="m-0">{stripInlineHtml(t("os.modeOff"))}</p>
          <p className="m-0">{stripInlineHtml(t("os.modeTpdf"))}</p>
          <p className="m-0">{stripInlineHtml(t("os.modeShaped"))}</p>
          <p className="m-0">{stripInlineHtml(t("os.modeTip"))}</p>
        </div>
      </ParamGroup>
    </section>
  );
}
