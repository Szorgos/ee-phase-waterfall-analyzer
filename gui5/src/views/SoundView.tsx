import { QueuePanel } from "@/components/QueuePanel";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { usePlayerStore } from "@/store/playerStore";
import type { ViewSlots } from "@/types/layout";
import { AnalogStage } from "./sound/AnalogStage";
import { DspChainInspector } from "./sound/DspChainInspector";
import { EqHeaderControls } from "./sound/EqHeaderControls";
import { EqInspectorPanel } from "./sound/EqInspectorPanel";
import { EqSpectrumCanvas } from "./sound/EqSpectrumCanvas";
import {
  BassMetersCanvas,
  ConvolverIrCanvas,
  LimiterMetersCanvas,
  LiveSpectrumCanvas,
} from "./sound/ModuleStageCanvas";
import { ProfileToolbar } from "./sound/ProfileToolbar";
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
import { WayEqDialog } from "./sound/WayEqDialog";

function SoundStage() {
  const selectedModule = useDspStore((s) => s.selectedModule);
  const stageMode = useDspStore((s) => s.stageMode);

  // R5: egyszerre kizárólag egy színpadvászon mountolódik és rajzol
  if (stageMode === "waterfall") {
    return <WaterfallCanvas />;
  }

  if (stageMode === "analog") {
    return <AnalogStage />;
  }

  if (selectedModule === "eq") {
    return (
      <div className="flex flex-col gap-2.5 h-full min-h-0">
        <EqHeaderControls />
        <EqSpectrumCanvas />
      </div>
    );
  }

  if (selectedModule === "convolver") {
    return <ConvolverIrCanvas />;
  }

  if (selectedModule === "limiter") {
    return <LimiterMetersCanvas />;
  }

  if (selectedModule === "bass") {
    return <BassMetersCanvas />;
  }

  return <LiveSpectrumCanvas />;
}

function SelectedModulePanel() {
  const selectedModule = useDspStore((s) => s.selectedModule);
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
      case "stereo":
        return <StereoPanel />;
      case "mono":
        return <MonoPanel />;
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
    <fieldset
      disabled={offline}
      aria-disabled={offline || undefined}
      className="border-0 p-0 m-0 min-w-0 disabled:opacity-65"
    >
      {panel}
    </fieldset>
  );
}

function SoundInspector() {
  const queuePanelInSound = usePlayerStore((s) => s.queuePanelInSound);

  if (queuePanelInSound) {
    return (
      <div className="flex flex-col flex-1 min-h-0">
        <QueuePanel showBackToChain />
        <WayEqDialog />
      </div>
    );
  }

  return (
    <div className="flex flex-col flex-1 min-h-0 gap-3">
      <div className="shrink-0 max-h-[42%] overflow-y-auto pe-1">
        <DspChainInspector />
      </div>
      <div className="flex-1 min-h-0 overflow-y-auto pe-1 border-t border-border pt-3">
        <SelectedModulePanel />
      </div>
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
