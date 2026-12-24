import { useEffect } from "react";
import { replacesRunning } from "@/dsp/roomAnalysis";
import { useToolsStore } from "@/store/toolsStore";
import { optionsFor } from "@/views/measure/measureViews";
import { nextMissing, type MeasureModel } from "@/views/measure/useMeasureModel";

/** A tartomány állításakor (gépelés, húzás) ennyi nyugalom után megy új kérés; az első kép azonnal. */
const RANGE_SETTLE_MS = 300;

/** Függ-e olyan kérés, amelyet a `nextKey` kérésnek meg kell várnia (amit leváltana, azt nem). */
function blocksNext(analysis: Record<string, { status: string }>, nextKey: string): boolean {
  return Object.entries(analysis).some(([key, e]) => e.status === "pending" && !replacesRunning(nextKey, key));
}

/**
 * F3 automatikus elemzés (terv 4. kérdés, „A”): a nézet hiányzó eredményeit a felület magától kéri, egyszerre
 * egyet. Amíg bármelyik kérés függ, nem küld újat (a motor sora legfeljebb 8 kérést fogad, fölötte BUSY); kivétel a
 * vízesés tartományváltása, ahol az új kérés a motorban leváltja a régit (`replacesRunning`). A hibás
 * kérést nem ismétli magától: az „Újra” gomb kéri újra. Ami már megvan, azt nem kéri újra (gyorsítótár). Egy önálló nézet és az
 * oldala ugyanazt is kérheti: a küldés előtt a tároló friss állapota dönt, ezért csak egy kérés megy el.
 */
export function useAutoAnalysis(model: MeasureModel): void {
  const analysis = useToolsStore((s) => s.room.analysis);
  const pointsSyncing = useToolsStore((s) => s.room.pointsSyncing);
  const request = useToolsStore((s) => s.requestRoomAnalysis);
  const { connected, requests, view, params, channel } = model;
  // J1: amíg a pontlista-szinkron fut, nem küldünk elemzést elavult `has_ir` alapján.
  const next = connected && !pointsSyncing ? nextMissing(requests, analysis) : null;
  const nextKey = next?.key ?? null;
  const waiting = nextKey !== null && blocksNext(analysis, nextKey);

  useEffect(() => {
    if (!next || waiting) return;
    const send = () => {
      const now = useToolsStore.getState().room.analysis;
      if (now[next.key] || blocksNext(now, next.key)) return;
      request(next.pointId, channel, next.kind, params.bands, optionsFor(view, params));
    };
    const family = `${next.pointId}:${channel}:${next.kind}-b`;
    const ranged = next.key.startsWith(family) && Object.keys(analysis).some((k) => k.startsWith(family));
    if (!ranged) {
      send();
      return;
    }
    const id = window.setTimeout(send, RANGE_SETTLE_MS);
    return () => window.clearTimeout(id);
    // A kulcs minden paramétert tartalmaz (pont, csatorna, fajta, sáv, ablak, ciklus).
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [nextKey, waiting]);
}

/** A hibás kérések újrakérése (az „Újra” gomb): a hibás bejegyzések törlődnek, és az automatikus elemzés sorban kéri. */
export function retryFailed(model: MeasureModel): void {
  const keys = model.requests.filter((_, i) => model.entries[i]?.status === "error").map((r) => r.key);
  useToolsStore.getState().forgetFailedAnalyses(keys);
}
