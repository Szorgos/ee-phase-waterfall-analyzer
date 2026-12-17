import { useEffect } from "react";
import { useToolsStore } from "@/store/toolsStore";
import { optionsFor } from "@/views/measure/measureViews";
import { nextMissing, type MeasureModel } from "@/views/measure/useMeasureModel";

/**
 * F3 automatikus elemzés (terv 4. kérdés, „A”): a nézet hiányzó eredményeit a felület magától kéri, egyszerre
 * egyet. Amíg bármelyik kérés függ, nem küld újat (a motor sora legfeljebb 8 kérést fogad, fölötte BUSY). A hibás
 * kérést nem ismétli magától: az „Újra” gomb kéri újra. Ami már megvan, azt nem kéri újra (gyorsítótár).
 */
export function useAutoAnalysis(model: MeasureModel): void {
  const analysis = useToolsStore((s) => s.room.analysis);
  const pointsSyncing = useToolsStore((s) => s.room.pointsSyncing);
  const request = useToolsStore((s) => s.requestRoomAnalysis);
  const { connected, requests, view, params, channel } = model;
  // J1: amíg a pontlista-szinkron fut, nem küldünk elemzést elavult `has_ir` alapján.
  const next = connected && !pointsSyncing ? nextMissing(requests, analysis) : null;
  const anyPending = Object.values(analysis).some((e) => e.status === "pending");
  const nextKey = next?.key ?? null;

  useEffect(() => {
    if (!next || anyPending) return;
    request(next.pointId, channel, next.kind, params.bands, optionsFor(view, params));
    // A kulcs minden paramétert tartalmaz (pont, csatorna, fajta, sáv, ablak, ciklus).
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [nextKey, anyPending]);
}

/** A hibás kérések újrakérése (az „Újra” gomb): a hibás bejegyzések törlődnek, és az automatikus elemzés sorban kéri. */
export function retryFailed(model: MeasureModel): void {
  const keys = model.requests.filter((_, i) => model.entries[i]?.status === "error").map((r) => r.key);
  useToolsStore.getState().forgetFailedAnalyses(keys);
}
