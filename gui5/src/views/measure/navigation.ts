import { useAppStore } from "@/store/appStore";
import { useMeasureStore } from "@/views/measure/measureStore";
import type { MeasureViewId } from "@/views/measure/measureViews";

/**
 * F3: az Eszközök › Mérés nézet megnyitása bárhonnan (Eszközök kártya, Hangzás menü, a mérés dialógus „Eredmény
 * megnézése” gombja). Ha nézet vagy pont is van megadva, azt választja ki, és az Elemzés oldalra visz; nézet nélkül
 * (az Eszközök kártyájáról) az Eredmény oldal nyílik.
 */
export function openMeasureView(view?: MeasureViewId, pointId?: number): void {
  const app = useAppStore.getState();
  if (app.activeView !== "tools") app.setActiveView("tools");
  app.setToolsPage("measure");
  const m = useMeasureStore.getState();
  m.setPage(view ? "analysis" : "result");
  if (view) m.setView(view);
  if (pointId !== undefined) m.selectPoint(pointId);
}
