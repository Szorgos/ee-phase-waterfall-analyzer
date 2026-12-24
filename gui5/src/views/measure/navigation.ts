import { useAppStore } from "@/store/appStore";
import { useMeasureStore, type MeasurePage } from "@/views/measure/measureStore";
import type { MeasureViewId } from "@/views/measure/measureViews";

/**
 * F3: az Eszközök › Mérés nézet megnyitása bárhonnan (Eszközök kártya, Hangzás menü, a mérés dialógus „Eredmény
 * megnézése” gombja). Ha nézet vagy pont is van megadva, azt választja ki, és az Elemzés oldalra visz; nézet nélkül
 * (az Eszközök kártyájáról) az Eredmény oldal nyílik. A `page` ezt felülírja: a mérés ablaka az Eredmény oldalra visz, a
 * Frekvenciamenet nézet előre kiválasztva (az Elemzés onnan egy kattintás).
 */
export function openMeasureView(view?: MeasureViewId, pointId?: number, page?: MeasurePage): void {
  const app = useAppStore.getState();
  if (app.activeView !== "tools") app.setActiveView("tools");
  app.setToolsPage("measure");
  const m = useMeasureStore.getState();
  m.setPage(page ?? (view ? "analysis" : "result"));
  if (view) m.setView(view);
  if (pointId !== undefined) m.selectPoint(pointId);
}
