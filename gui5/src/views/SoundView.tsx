import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import type { ViewSlots } from "@/types/layout";
import { DspChainInspector } from "./sound/DspChainInspector";
import { EqHeaderControls } from "./sound/EqHeaderControls";
import { EqInspectorPanel } from "./sound/EqInspectorPanel";
import { EqSpectrumCanvas } from "./sound/EqSpectrumCanvas";
import { ProfileToolbar } from "./sound/ProfileToolbar";

function SoundStage() {
  const lang = useAppStore((s) => s.lang);
  const selectedModule = useDspStore((s) => s.selectedModule);
  const stageMode = useDspStore((s) => s.stageMode);
  const t = (key: string) => translate(lang, key);

  if (stageMode === "curve" && selectedModule === "eq") {
    return (
      <div className="flex flex-col gap-2.5 h-full min-h-0">
        <EqHeaderControls />
        <EqSpectrumCanvas />
      </div>
    );
  }

  return (
    <div className="flex flex-col gap-3 h-full min-h-0">
      <div className="flex-1 min-h-[260px] rounded-md border border-border bg-surface-1 p-4 flex items-center justify-center text-ink-muted text-[13px]">
        {selectedModule} · {stageMode === "waterfall" ? t("ui5.stageWaterfall") : t("ui5.stageCurve")}
      </div>
    </div>
  );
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
