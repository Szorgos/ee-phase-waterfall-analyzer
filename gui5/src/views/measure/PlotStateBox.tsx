import { AlertTriangle, Loader2, RotateCcw } from "lucide-react";
import type { ChartState } from "@/components/chart/MeasureChart";
import type { T } from "@/views/measure/useMeasureModel";

/** Ami a kép helyén áll, amíg nincs mit rajzolni: számolás, hiba (újrakéréssel) vagy az ok, hogy miért nincs kép. */
export function PlotStateBox({ state, testId, className, t }: { state: ChartState; testId: string; className: string; t: T }) {
  const loading = state.kind === "loading";
  const boxed = state.kind === "empty" || state.kind === "error" || state.kind === "blocked";
  return (
    <div className={`relative w-full rounded-md border border-border bg-surface-0 overflow-hidden flex items-center justify-center p-3 ${className}`} data-testid={`${testId}-wrap`}>
      <div
        className="flex flex-col items-center gap-2 text-center text-[12px] text-ink-muted max-w-[44ch]"
        data-testid={`${testId}-state`}
        data-state={boxed ? state.kind : loading ? "loading" : "empty"}
      >
        {state.kind === "error" ? (
          <>
            <span className="flex items-center gap-1.5 text-ink" role="alert" data-testid={state.testId}>
              <AlertTriangle size={13} className="text-danger shrink-0" aria-hidden="true" />
              {state.text}
            </span>
            {state.onRetry && (
              <button type="button" className="aq-btn" onClick={state.onRetry} data-testid={`${testId}-retry`}>
                <RotateCcw size={12} aria-hidden="true" />
                <span>{t("chart.retry")}</span>
              </button>
            )}
          </>
        ) : loading ? (
          <span className="flex items-center gap-1.5">
            <Loader2 size={13} className="animate-spin" aria-hidden="true" />
            {t("chart.loading")}
          </span>
        ) : (
          <span>{state.kind === "blocked" || state.kind === "empty" ? state.text : t("chart.noData")}</span>
        )}
      </div>
    </div>
  );
}
