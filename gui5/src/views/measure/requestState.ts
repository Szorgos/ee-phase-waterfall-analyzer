import type { ChartState } from "@/components/chart/MeasureChart";
import type { RoomAnalysisEntry } from "@/dsp/roomAnalysis";
import type { AnalysisKind } from "@/ws/protocol";
import { retryFailed } from "@/views/measure/useAutoAnalysis";
import { analysisErrorText, type MeasureModel, type T } from "@/views/measure/useMeasureModel";

/**
 * Egy kérés állapota egy több elemzésből álló nézetben: a nézet egészének akadálya (nincs impulzusválasz, nincs kapcsolat)
 * mindegyikre érvényes, a hiba és a számolás kérésenként külön.
 */
export function requestState(model: MeasureModel, kind: AnalysisKind, outer: ChartState, t: T): { entry: RoomAnalysisEntry | undefined; state: ChartState } {
  const i = model.requests.findIndex((r) => r.kind === kind);
  const entry = i >= 0 ? model.entries[i] : undefined;
  if (outer.kind === "blocked") return { entry, state: outer };
  if (entry?.status === "error" && !entry.result)
    return {
      entry,
      state: { kind: "error", text: analysisErrorText(t, entry.error ?? "ERROR"), onRetry: model.connected ? () => retryFailed(model) : undefined },
    };
  return { entry, state: entry?.status === "ok" ? { kind: "ready" } : { kind: "loading" } };
}
