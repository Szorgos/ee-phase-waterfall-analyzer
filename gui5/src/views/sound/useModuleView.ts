import { HARMONICS_CAP } from "@/dsp/harmonics";
import { useDspStore } from "@/store/dspStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import { usePlayerStore } from "@/store/playerStore";

/**
 * Nyitva van-e egy modul saját, kártyás oldalpanelje a lánclista helyén (Felharmonikusok): `docked` a színpad mellett,
 * `drawer` fiókban. Alsó panelnél a beállítás a lista melletti részletben áll, ez akkor `null`.
 */
export function useModuleView(): "docked" | "drawer" | null {
  const queue = usePlayerStore((s) => s.queuePanelInSound);
  const open = useDspStore((s) => s.selectedModule === "harmonics" && s.moduleParamsOpen && s.caps.includes(HARMONICS_CAP));
  const drawer = useInspectorDockStore((s) => s.isDrawer);
  const bottom = useInspectorDockStore((s) => s.dock === "bottom");
  if (queue || !open || (bottom && !drawer)) return null;
  return drawer ? "drawer" : "docked";
}
