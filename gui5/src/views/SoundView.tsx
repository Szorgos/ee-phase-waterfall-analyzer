import { useState } from "react";
import { BandLabelStrip } from "@/components/charts/BandLabelStrip";
import { HideModuleTitleRow } from "@/components/ParamControls";
import { QueuePanel } from "@/components/QueuePanel";
import { Card } from "@/components/ui/Card";
import { visibleUBounds } from "@/dsp/eqView";
import { makeFreqAxis } from "@/dsp/freqAxis";
import { HelpLink } from "@/help/HelpLink";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import { useQuietPaused } from "@/store/quietStore";
import type { ViewSlots } from "@/types/layout";
import type { ChainModuleId } from "@/ws/protocol";
import { AnalogStage } from "./sound/AnalogStage";
import { CompareCurves, type EqCompareCursorReadout } from "./sound/CompareCurves";
import { CurveSwitches } from "./sound/CurveSwitches";
import { DspChainInspector } from "./sound/DspChainInspector";
import { EqBandTable } from "./sound/EqBandTable";
import { EqHeaderControls } from "./sound/EqHeaderControls";
import { EqInspectorPanel } from "./sound/EqInspectorPanel";
import { EQ_CANVAS_PAD_L, EQ_CANVAS_PAD_R, EqSpectrumCanvas } from "./sound/EqSpectrumCanvas";
import {
  BassMetersCanvas,
  LimiterMetersCanvas,
  LiveSpectrumCanvas,
} from "./sound/ModuleStageCanvas";
import { ConvolverStage } from "./sound/ConvolverStage";
import { ProfileToolbar } from "./sound/ProfileToolbar";
import { QuietNotice } from "./sound/QuietNotice";
import { SoundStatusRow } from "./sound/SoundStatusRow";
import { TargetDownloadNotice } from "./sound/TargetDownloadNotice";
import { SpectrogramStage } from "./sound/spectrogram/SpectrogramStage";
import { VisualStage } from "./sound/VisualStage";
import { WaterfallCanvas } from "./sound/WaterfallCanvas";
import { AutogainPanel } from "./sound/modules/AutogainPanel";
import { BassPanel } from "./sound/modules/BassPanel";
import { ConvolverPanel } from "./sound/modules/ConvolverPanel";
import { CrossfeedPanel } from "./sound/modules/CrossfeedPanel";
import { LimiterPanel } from "./sound/modules/LimiterPanel";
import { LoudnessPanel } from "./sound/modules/LoudnessPanel";
import { MagicPanel } from "./sound/modules/MagicPanel";
import { MonoPanel } from "./sound/modules/MonoPanel";
import { OutputsPanel } from "./sound/modules/OutputsPanel";
import { OutstagePanel } from "./sound/modules/OutstagePanel";
import { StereoPanel } from "./sound/modules/StereoPanel";
import { SubsonicPanel } from "./sound/modules/SubsonicPanel";
import { WayEqDialog } from "./sound/WayEqDialog";
import { COMPRESSOR_CAP } from "@/dsp/compressor";
import { HARMONICS_CAP } from "@/dsp/harmonics";
import { CompressorCards, CompressorInspector } from "./sound/compressor/CompressorInspector";
import { CompressorStage } from "./sound/compressor/CompressorStage";
import { HarmonicsCards, HarmonicsInspector } from "./sound/harmonics/HarmonicsInspector";
import { HarmonicsStage } from "./sound/harmonics/HarmonicsStage";
import { useModuleView } from "./sound/useModuleView";
import { useEqChartRange } from "./sound/useEqChartRange";

function EqStageCard() {
  const chartRange = useEqChartRange();
  const eqZoomX = useDspStore((s) => s.eqZoomX);
  const eqPanCenterU = useDspStore((s) => s.eqPanCenterU);
  const showBandLabelsEq = useDspStore((s) => s.showBandLabelsEq);
  const eqExpanded = useDspStore((s) => s.eqExpanded);
  const [cursor, setCursor] = useState<EqCompareCursorReadout | null>(null);

  const axis = makeFreqAxis(chartRange);
  const { uMin, uMax } = visibleUBounds(eqZoomX, eqPanCenterU);

  return (
    <Card as="section" className="aq-sound-stage-card aq-sound-stage-card-eq">
      <EqHeaderControls />
      <CurveSwitches />
      <div className="aq-eq-frame" data-expanded={eqExpanded || undefined}>
        {showBandLabelsEq && (
          <BandLabelStrip
            axis={axis}
            uMin={uMin}
            uMax={uMax}
            padL={EQ_CANVAS_PAD_L}
            padR={EQ_CANVAS_PAD_R}
            testId="eq-band-label-strip"
          />
        )}
        <EqSpectrumCanvas onCursorReadout={setCursor} notesBelow />
        <QuietNotice place="over" />
      </div>
      <TargetDownloadNotice />
      <CompareCurves cursor={cursor} />
      <EqBandTable />
      <SoundStatusRow />
    </Card>
  );
}

function SoundStage() {
  const selectedModule = useDspStore((s) => s.selectedModule);
  const harmonics = useDspStore((s) => s.caps.includes(HARMONICS_CAP));
  const compressor = useDspStore((s) => s.caps.includes(COMPRESSOR_CAP));
  const stageMode = useDspStore((s) => s.stageMode);

  const quiet = useQuietPaused();

  // „Audiofil úri huncutság”: a folyamatosan mozgó nézetek szünetben el sem készülnek
  if (quiet && stageMode !== "curve") {
    return (
      <Card as="section" className="aq-sound-stage-card">
        <QuietNotice place="stage" />
        <SoundStatusRow />
      </Card>
    );
  }

  // R5: egyszerre kizárólag egy színpadvászon mountolódik és rajzol
  if (stageMode === "waterfall") {
    return (
      <Card as="section" className="aq-sound-stage-card">
        <WaterfallCanvas />
        <SoundStatusRow />
      </Card>
    );
  }

  if (stageMode === "analog") {
    return (
      <Card as="section" className="aq-sound-stage-card aq-sound-stage-card-analog">
        <AnalogStage />
      </Card>
    );
  }

  if (stageMode === "visual") {
    return (
      <Card as="section" className="aq-sound-stage-card">
        <VisualStage />
        <SoundStatusRow />
      </Card>
    );
  }

  if (stageMode === "spectrogram") {
    return (
      <Card as="section" className="aq-sound-stage-card">
        <SpectrogramStage />
      </Card>
    );
  }

  if (selectedModule === "eq") {
    return <EqStageCard />;
  }

  if (selectedModule === "harmonics" && harmonics) {
    return <HarmonicsStage />;
  }

  if (selectedModule === "compressor" && compressor) {
    return <CompressorStage />;
  }

  if (selectedModule === "convolver") {
    return (
      <Card as="section" className="aq-sound-stage-card">
        <ConvolverStage />
        <SoundStatusRow />
      </Card>
    );
  }

  if (selectedModule === "limiter") {
    return (
      <Card as="section" className="aq-sound-stage-card">
        <LimiterMetersCanvas />
        <QuietNotice place="row" />
        <SoundStatusRow />
      </Card>
    );
  }

  if (selectedModule === "bass") {
    return (
      <Card as="section" className="aq-sound-stage-card">
        <BassMetersCanvas />
        <QuietNotice place="row" />
        <SoundStatusRow />
      </Card>
    );
  }

  return (
    <Card as="section" className="aq-sound-stage-card">
      <LiveSpectrumCanvas />
      <QuietNotice place="row" />
      <SoundStatusRow />
    </Card>
  );
}

function ModulePanel({ selectedModule }: { selectedModule: ChainModuleId }) {
  const offline = useAppStore((s) => s.connectionPhase !== "connected");

  const panel = (() => {
    switch (selectedModule) {
      case "eq":
        return <EqInspectorPanel />;
      case "crossfeed":
        return <CrossfeedPanel />;
      case "convolver":
        return <ConvolverPanel />;
      case "limiter":
        return <LimiterPanel />;
      case "loudness":
        return <LoudnessPanel />;
      case "bass":
        return <BassPanel />;
      case "harmonics":
        return <HarmonicsCards header={false} />;
      case "compressor":
        return <CompressorCards header={false} />;
      case "stereo":
        return <StereoPanel />;
      case "mono":
        return <MonoPanel />;
      case "subsonic":
        return <SubsonicPanel />;
      case "autogain":
        return <AutogainPanel />;
      case "outstage":
        return <OutstagePanel />;
      case "magic":
        return <MagicPanel />;
      case "outputs":
        return <OutputsPanel />;
    }
  })();

  // 4b #3: Motor nélkül minden modulparaméter-vezérlő letiltva (fieldset disabled)
  return (
    <>
    <HelpLink topic={`module.${selectedModule}`} inline />
    <fieldset
      disabled={offline}
      aria-disabled={offline || undefined}
      className="border-0 p-0 m-0 min-w-0 disabled:opacity-65"
    >
      {panel}
    </fieldset>
    </>
  );
}

function SoundInspector() {
  const queuePanelInSound = usePlayerStore((s) => s.queuePanelInSound);
  const stageMode = useDspStore((s) => s.stageMode);
  const moduleView = useModuleView();

  const compressor = useDspStore((s) => s.selectedModule === "compressor");
  if (moduleView) return compressor ? <CompressorInspector /> : <HarmonicsInspector />;

  if (queuePanelInSound) {
    return (
      <div className="flex flex-col flex-1 min-h-0">
        <QueuePanel showBackToChain />
        <WayEqDialog />
      </div>
    );
  }

  // 5.1.1: egyetlen görgetés (az inspektor keretéé); a lista a teljes sávot kapja, a kijelölt modul
  // beállítása a modulsora alatt nyílik le (harmonika), nem a sáv alsó felében.
  return (
    <div className="flex flex-col shrink-0 e2-sound-insp">
      <DspChainInspector
        renderParams={(id) => (
          <HideModuleTitleRow>
            <ModulePanel selectedModule={id} />
          </HideModuleTitleRow>
        )}
      />
      <HelpLink topic={`stage.${stageMode}`} />
      <WayEqDialog />
    </div>
  );
}

export function buildSoundViewSlots(): ViewSlots {
  return {
    toolbar: <ProfileToolbar />,
    stage: <SoundStage />,
    inspector: <SoundInspector />,
  };
}
