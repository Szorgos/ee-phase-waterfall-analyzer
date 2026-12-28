import { useT } from "@/views/measure/useMeasureModel";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import { usePlayerStore } from "@/store/playerStore";

/**
 * „Ugrás a DSP-lánchoz”: a Hangzás nézet legelső Tab-állomása, csak fókuszban látszik. Enterre a lánc első moduljára lép
 * (különben 32 Tab kellene odáig). Ha a listát most más takarja (a sor, egy modul saját panelje, a becsukott fiók), előbb
 * azt hozza vissza.
 */
export function SkipToChain() {
  const t = useT();
  const activeView = useAppStore((s) => s.activeView);
  if (activeView !== "sound") return null;

  const jump = () => {
    usePlayerStore.getState().setQueuePanelInSound(false);
    if (useInspectorDockStore.getState().isDrawer) useAppStore.getState().setInspectorOpen(true);
    const focusFirst = () => {
      const first = document.querySelector<HTMLElement>('[id^="dsp-name-"]');
      first?.focus();
      return first !== null;
    };
    // A lista (és fiókként a panel) a fenti váltások után kerül a helyére
    setTimeout(() => {
      const dsp = useDspStore.getState();
      if (focusFirst() || !dsp.moduleParamsOpen) return;
      // A Felharmonikusok és a Kompresszor saját panelje a lista helyén áll: becsukva a lista jön vissza
      dsp.toggleModuleParams(dsp.selectedModule);
      setTimeout(focusFirst, 0);
    }, 0);
  };
  return (
    <button type="button" className="aq-btn e2-skip" onClick={jump} data-testid="btn-skip-to-chain">
      {t("chain.skip")}
      <span aria-hidden="true"> · Enter</span>
    </button>
  );
}
