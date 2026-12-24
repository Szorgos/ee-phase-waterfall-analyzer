import type { ChartState } from "@/components/chart/MeasureChart";
import type { RoomAnalysisEntry } from "@/dsp/roomAnalysis";
import { useToolsStore } from "@/store/toolsStore";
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

/** Mi akadályozza a nézetet (a szöveg kulcsa); `null`: semmi. A „több pont” nézeteknél az is ok, hogy egy pont sem látszik. */
export function blockedKey(model: MeasureModel, multiPoint: boolean, loadedFromFile: boolean): string | null {
  if (model.requests.length === 0) return !model.anyIr ? (loadedFromFile ? "room.an.noIrLoaded" : "room.an.noIr") : multiPoint ? "meas.noVisible" : "room.an.noIr";
  return !model.connected && !model.entries.some((e) => e?.result) ? "room.an.offline" : null;
}

/** Egy önálló nézet egészének állapota: csak az akadály (a kérések állapotát a `requestState` adja). */
export function useOuterState(model: MeasureModel, t: T): ChartState {
  const loadedFromFile = useToolsStore((s) => s.room.loadedFromFile);
  const key = blockedKey(model, false, loadedFromFile);
  return key ? { kind: "blocked", text: t(key) } : { kind: "ready" };
}
