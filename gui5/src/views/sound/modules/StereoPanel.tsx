import {
  ModulePanelHeader,
  ParamGroup,
  ParamSelect,
  ParamSlider,
  ParamToggle,
} from "@/components/ParamControls";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { DEFAULT_STEREO, useDspStore } from "@/store/dspStore";

const STEREO_MODE_KEYS = [
  "st.modeLrLr",
  "st.modeLrMs",
  "st.modeMsLr",
  "st.modeLrLl",
  "st.modeLrRr",
  "st.modeLrLp",
  "st.modeLrRl",
] as const;

/**
 * Stereo Tools paraméterpanel (F-039): A/B + 20 paraméter, 340 px-en is átlátható 4 csoportban.
 */
export function StereoPanel() {
  const lang = useAppStore((s) => s.lang);
  const enabled = useDspStore((s) => s.modules.stereo);
  const compare = useDspStore((s) => s.ab.stereo);
  const st = useDspStore((s) => s.stereo);
  const setModuleEnabled = useDspStore((s) => s.setModuleEnabled);
  const setModuleCompare = useDspStore((s) => s.setModuleCompare);
  const setStereo = useDspStore((s) => s.setStereo);

  const t = (key: string) => translate(lang, key);

  return (
    <section className="flex flex-col gap-3" data-testid="panel-stereo">
      <ModulePanelHeader
        title="Stereo Tools"
        enabled={enabled}
        onToggle={(next) => setModuleEnabled("stereo", next)}
        compare={compare}
        onCompareChange={(orig) => setModuleCompare("stereo", orig)}
        testIdPrefix="st"
      />

      {/* 1. Sztereó tér és fázis */}
      <ParamGroup title={t("ctl.stMode")} defaultOpen>
        <ParamSelect
          label={t("ctl.stMode")}
          value={st.mode}
          options={STEREO_MODE_KEYS.map((k, value) => ({ value, label: t(k) }))}
          onChange={(mode) => setStereo({ mode })}
          testId="select-st-mode"
        />
        <ParamSlider
          label={t("ctl.stStereoBase")}
          value={st.stereoBase}
          def={DEFAULT_STEREO.stereoBase}
          min={-1}
          max={1}
          step={0.01}
          sign
          onChange={(stereoBase) => setStereo({ stereoBase })}
          testId="input-st-base"
        />
        <ParamSlider
          label={t("ctl.stStereoPhase")}
          value={st.stereoPhase}
          def={DEFAULT_STEREO.stereoPhase}
          min={0}
          max={360}
          step={1}
          unit="°"
          onChange={(stereoPhase) => setStereo({ stereoPhase })}
          testId="input-st-phase"
        />
        <ParamSlider
          label={t("ctl.stDelay")}
          value={st.delay}
          def={DEFAULT_STEREO.delay}
          min={-20}
          max={20}
          step={0.01}
          unit="ms"
          sign
          onChange={(delay) => setStereo({ delay })}
          testId="input-st-delay"
        />
      </ParamGroup>

      {/* 2. Mid / Side */}
      <ParamGroup title="Mid / Side" defaultOpen>
        <ParamSlider
          label={t("ctl.stMlev")}
          value={st.mlev}
          def={DEFAULT_STEREO.mlev}
          min={-36}
          max={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(mlev) => setStereo({ mlev })}
          testId="input-st-mlev"
        />
        <ParamSlider
          label={t("ctl.stMpan")}
          value={st.mpan}
          def={DEFAULT_STEREO.mpan}
          min={-1}
          max={1}
          step={0.01}
          sign
          onChange={(mpan) => setStereo({ mpan })}
          testId="input-st-mpan"
        />
        <ParamSlider
          label={t("ctl.stSlev")}
          value={st.slev}
          def={DEFAULT_STEREO.slev}
          min={-36}
          max={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(slev) => setStereo({ slev })}
          testId="input-st-slev"
        />
        <ParamSlider
          label={t("ctl.stSbal")}
          value={st.sbal}
          def={DEFAULT_STEREO.sbal}
          min={-1}
          max={1}
          step={0.01}
          sign
          onChange={(sbal) => setStereo({ sbal })}
          testId="input-st-sbal"
        />
      </ParamGroup>

      {/* 3. Csatornakapcsolók és Softclip */}
      <ParamGroup title="L / R & Softclip" defaultOpen>
        <ParamToggle
          label={t("ctl.stMutel")}
          checked={st.mutel}
          onChange={(mutel) => setStereo({ mutel })}
          testId="toggle-st-mutel"
        />
        <ParamToggle
          label={t("ctl.stMuter")}
          checked={st.muter}
          onChange={(muter) => setStereo({ muter })}
          testId="toggle-st-muter"
        />
        <ParamToggle
          label={t("ctl.stPhasel")}
          checked={st.phasel}
          onChange={(phasel) => setStereo({ phasel })}
          testId="toggle-st-phasel"
        />
        <ParamToggle
          label={t("ctl.stPhaser")}
          checked={st.phaser}
          onChange={(phaser) => setStereo({ phaser })}
          testId="toggle-st-phaser"
        />
        <ParamToggle
          label={t("ctl.stSoftclip")}
          checked={st.softclip}
          onChange={(softclip) => setStereo({ softclip })}
          testId="toggle-st-softclip"
        />
        {st.softclip && (
          <ParamSlider
            label={t("ctl.stScLevel")}
            value={st.scLevel}
            def={DEFAULT_STEREO.scLevel}
            min={1}
            max={100}
            step={0.1}
            onChange={(scLevel) => setStereo({ scLevel })}
            testId="input-st-sclevel"
          />
        )}
      </ParamGroup>

      {/* 4. Egyensúly és szintek */}
      <ParamGroup title="Balance & Gain" defaultOpen>
        <ParamSlider
          label={t("ctl.stBalanceIn")}
          value={st.balanceIn}
          def={DEFAULT_STEREO.balanceIn}
          min={-1}
          max={1}
          step={0.01}
          sign
          onChange={(balanceIn) => setStereo({ balanceIn })}
          testId="input-st-balin"
        />
        <ParamSlider
          label={t("ctl.stBalanceOut")}
          value={st.balanceOut}
          def={DEFAULT_STEREO.balanceOut}
          min={-1}
          max={1}
          step={0.01}
          sign
          onChange={(balanceOut) => setStereo({ balanceOut })}
          testId="input-st-balout"
        />
        <ParamSlider
          label="Dry"
          value={st.dry}
          def={DEFAULT_STEREO.dry}
          min={-100}
          max={20}
          step={0.1}
          unit="dB"
          sign
          offAt={-100}
          onChange={(dry) => setStereo({ dry })}
          testId="input-st-dry"
        />
        <ParamSlider
          label="Wet"
          value={st.wet}
          def={DEFAULT_STEREO.wet}
          min={-100}
          max={20}
          step={0.1}
          unit="dB"
          sign
          offAt={-100}
          onChange={(wet) => setStereo({ wet })}
          testId="input-st-wet"
        />
        <ParamSlider
          label={t("ctl.inGain")}
          value={st.inputGain}
          def={DEFAULT_STEREO.inputGain}
          min={-36}
          max={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(inputGain) => setStereo({ inputGain })}
          testId="input-st-ingain"
        />
        <ParamSlider
          label={t("ctl.outGain")}
          value={st.outputGain}
          def={DEFAULT_STEREO.outputGain}
          min={-36}
          max={36}
          step={0.1}
          unit="dB"
          sign
          onChange={(outputGain) => setStereo({ outputGain })}
          testId="input-st-outgain"
        />
      </ParamGroup>
    </section>
  );
}
