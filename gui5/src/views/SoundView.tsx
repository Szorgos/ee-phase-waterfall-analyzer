import { useDspStore } from "@/store/dspStore";
import type { ViewSlots } from "@/types/layout";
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

function SoundStage() {
  const selectedModule = useDspStore((s) => s.selectedModule);
  const stageMode = useDspStore((s) => s.stageMode);

  // R5: egyszerre kizárólag egy színpadvászon mountolódik és rajzol
  if (stageMode === "waterfall") {
    return <WaterfallCanvas />;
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

function SoundInspector() {
  const selectedModule = useDspStore((s) => s.selectedModule);

  return (
    <div className="flex flex-col flex-1 min-h-0 gap-3">
      <div className="shrink-0 max-h-[45%] overflow-y-auto pe-1">
        <DspChainInspector />
      </div>
      <div className="flex-1 min-h-0 overflow-y-auto pe-1 border-t border-border pt-3">
        {selectedModule === "eq" ? (
          <EqInspectorPanel />
        ) : (
          <div className="text-[12px] text-ink-muted">{selectedModule}</div>
        )}
      </div>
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
