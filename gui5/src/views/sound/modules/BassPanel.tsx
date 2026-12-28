import {
  ModulePanelHeader,
  ParamSlider,
  ParamToggle,
} from "@/components/ParamControls";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_BASS, useDspStore } from "@/store/dspStore";

/**
 * Bass Enhancer paraméterpanel (F-038): A/B + 9 paraméter (floor csak floorActive esetén).
 */
export function BassPanel() {
  const lang = useAppStore((s) => s.lang);
  const enabled = useDspStore((s) => s.modules.bass);
  const compare = useDspStore((s) => s.ab.bass);
  const bass = useDspStore((s) => s.bass);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setModuleCompare = useDspStore((s) => s.setModuleCompare);
  const setBass = useDspStore((s) => s.setBass);

  const t = (key: string) => translate(lang, key);

  return (
    <section className="flex flex-col gap-3" data-testid="panel-bass">
      <ModulePanelHeader
        title={t("mod.bass")}
        enabled={enabled}
        onToggle={(next) => setModuleEnabled("bass", next)}
        compare={compare}
        onCompareChange={(orig) => setModuleCompare("bass", orig)}
        testIdPrefix="bass"
      />

      <p className="m-0 text-[11px] leading-relaxed text-ink-muted">
        <strong className="font-semibold text-ink">{t("bass.principle")}</strong> {t("bass.desc")}
      </p>

      <div className="flex flex-col gap-2.5 e2-mod-params">
        <ParamSlider
          label={t("ctl.bassAmount")}
          value={bass.amount}
          def={DEFAULT_BASS.amount}
          min={-100}
          max={36}
          smin={-36}
          smax={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(amount) => setBass({ amount })}
          testId="input-bass-amount"
        />
        <ParamSlider
          label={t("ctl.bassHarmonics")}
          value={bass.harmonics}
          def={DEFAULT_BASS.harmonics}
          min={0.1}
          max={10}
          step={0.1}
          onChange={(harmonics) => setBass({ harmonics })}
          testId="input-bass-harmonics"
        />
        <ParamSlider
          label={t("ctl.bassScope")}
          value={bass.scope}
          def={DEFAULT_BASS.scope}
          min={10}
          max={250}
          step={1}
          unit="Hz"
          onChange={(scope) => setBass({ scope })}
          testId="input-bass-scope"
        />
        <ParamSlider
          label={t("ctl.bassBlend")}
          value={bass.blend}
          def={DEFAULT_BASS.blend}
          min={-10}
          max={10}
          step={1}
          sign
          hint={t("ctl.bassBlendHint")}
          onChange={(blend) => setBass({ blend })}
          testId="input-bass-blend"
        />
        <ParamToggle
          label={t("ctl.bassFloorActive")}
          checked={bass.floorActive}
          onChange={(floorActive) => setBass({ floorActive })}
          testId="toggle-bass-flooractive"
        />
        {bass.floorActive && (
          <ParamSlider
            label={t("ctl.bassFloor")}
            value={bass.floor}
            def={DEFAULT_BASS.floor}
            min={10}
            max={120}
            step={1}
            unit="Hz"
            onChange={(floor) => setBass({ floor })}
            testId="input-bass-floor"
          />
        )}
        <ParamToggle
          label={t("ctl.bassListen")}
          checked={bass.listen}
          onChange={(listen) => setBass({ listen })}
          testId="toggle-bass-listen"
        />
        <ParamSlider
          label={t("ctl.inGain")}
          value={bass.inputGain}
          def={DEFAULT_BASS.inputGain}
          min={-36}
          max={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(inputGain) => setBass({ inputGain })}
          testId="input-bass-ingain"
        />
        <ParamSlider
          label={t("ctl.outGain")}
          value={bass.outputGain}
          def={DEFAULT_BASS.outputGain}
          min={-36}
          max={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(outputGain) => setBass({ outputGain })}
          testId="input-bass-outgain"
        />
      </div>
    </section>
  );
}
