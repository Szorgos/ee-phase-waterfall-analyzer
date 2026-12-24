import type { ReactNode } from "react";
import type { ChartState } from "@/components/chart/MeasureChart";
import type { RoomAnalysisEntry } from "@/dsp/roomAnalysis";
import { decayTimeText, hzText, isMains, levelText, noiseHzText, ROOM_SPECTROGRAM_CAP } from "@/dsp/noiseRing";
import { useAppStore } from "@/store/appStore";
import type { AnalysisResonancesResult, RoomResonance, RoomSteadyNoise } from "@/ws/protocol";
import { SpectrogramPlot } from "@/views/measure/SpectrogramPlot";
import { retryFailed } from "@/views/measure/useAutoAnalysis";
import { analysisErrorText, type MeasureModel, type T } from "@/views/measure/useMeasureModel";

const CELL = "px-2 py-1 text-right font-mono tabular-nums whitespace-nowrap";
const HEAD = "px-2 py-1 font-normal align-bottom";

function List({ id, title, hint, empty, head, children }: { id: string; title: string; hint: string; empty: string | null; head: string[]; children: ReactNode }) {
  return (
    <section className="flex flex-col gap-1 min-w-0" data-testid={`noise-${id}`}>
      <h3 className="m-0 text-[13px] font-semibold text-ink">{title}</h3>
      <p className="m-0 text-[11px] text-ink-muted">{hint}</p>
      {empty !== null ? (
        <p className="m-0 text-[12px] text-ink" data-testid={`noise-${id}-empty`}>
          {empty}
        </p>
      ) : (
        <div className="overflow-auto max-h-[176px] max-md:max-h-none rounded-sm border border-border" tabIndex={0} role="group" aria-label={title}>
          <table className="w-full border-collapse text-[12px]">
            <thead className="bg-surface-1 text-[11px] text-ink-muted sticky top-0">
              <tr>
                {head.map((h, i) => (
                  <th key={h} scope="col" className={`${HEAD} ${i === 0 ? "text-left" : "text-right"}`}>
                    {h}
                  </th>
                ))}
              </tr>
            </thead>
            <tbody>{children}</tbody>
          </table>
        </div>
      )}
    </section>
  );
}

const Hz = ({ children }: { children: ReactNode }) => (
  <th scope="row" className="px-2 py-1 text-left font-mono font-semibold tabular-nums whitespace-nowrap text-ink">
    {children}
  </th>
);

function ModeRow({ r, lang, t }: { r: RoomResonance; lang: string; t: T }) {
  const time = decayTimeText(r, lang);
  return (
    <tr className="border-t border-border" data-testid="noise-mode-row" data-reliable={r.reliable ? "true" : "false"}>
      <Hz>{hzText(r.hz, lang)}</Hz>
      <td className={CELL}>{levelText(r.level_db, lang)}</td>
      {time !== null ? (
        <td className={CELL}>{time}</td>
      ) : (
        <td className="px-2 py-1 text-right text-ink-muted" title={t("noise.uncertainHint")}>
          {t("noise.uncertain")}
        </td>
      )}
    </tr>
  );
}

function NoiseRow({ n, lang, t }: { n: RoomSteadyNoise; lang: string; t: T }) {
  return (
    <tr className="border-t border-border" data-testid="noise-line-row">
      <Hz>{noiseHzText(n, lang)}</Hz>
      <td className="px-2 py-1 text-right">
        {t(isMains(n) ? "noise.mains" : "noise.other")}
        {n.uncertain && (
          <span className="text-ink-muted" title={t("noise.uncertainLineHint")}>
            {" "}
            · {t("noise.uncertain")}
          </span>
        )}
      </td>
    </tr>
  );
}

/** Egy kérés állapota: a nézet egészének akadálya (nincs IR, nincs kapcsolat) mindkettőre érvényes, a hiba és a számolás külön. */
function stateOf(model: MeasureModel, kind: "resonances" | "spectrogram", outer: ChartState, t: T): { entry: RoomAnalysisEntry | undefined; state: ChartState } {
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

/**
 * „Zaj vagy zengés” (a motor `room_resonances` képességével): fent a szoba zengései és az állandó zajok listája, alatta
 * egy mondat a teendőről, és ha a motor tudja (`room_spectrogram`), az idő–frekvencia kép. Bizonytalan zengésnél a
 * lecsengési idő helyén szó áll, nem szám. A kérést a Mérés nézet automatikus elemzése küldi, csak a nyitott nézethez.
 */
export function NoiseRingView({ model, state, t }: { model: MeasureModel; state: ChartState; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const list = stateOf(model, "resonances", state, t);
  const spec = stateOf(model, "spectrogram", state, t);
  const res: AnalysisResonancesResult | null = list.entry?.result?.kind === "resonances" ? list.entry.result : null;
  const spectrogram = spec.entry?.result?.kind === "spectrogram" ? spec.entry.result : null;
  const ls = list.state;

  return (
    <div className="flex flex-col gap-2 flex-1 min-h-0 overflow-auto" data-testid="noise-view">
      {res && ls.kind !== "blocked" ? (
        <>
          <div className="grid grid-cols-2 max-md:grid-cols-1 gap-x-5 gap-y-3 shrink-0">
            <List
              id="modes"
              title={t("noise.modesTitle")}
              hint={t("noise.modesHint")}
              empty={res.items.length === 0 ? t("noise.modesNone") : null}
              head={[t("noise.col.hz"), t("noise.col.level"), t("noise.col.decay")]}
            >
              {res.items.map((r) => (
                <ModeRow key={r.hz} r={r} lang={lang} t={t} />
              ))}
            </List>
            <List
              id="lines"
              title={t("noise.linesTitle")}
              hint={t("noise.linesHint")}
              empty={res.noises.length === 0 ? t("noise.linesNone") : null}
              head={[t("noise.col.hz"), t("noise.col.kind")]}
            >
              {res.noises.map((n) => (
                <NoiseRow key={n.hz} n={n} lang={lang} t={t} />
              ))}
            </List>
          </div>
          <p className="m-0 text-[12px] text-ink shrink-0" data-testid="noise-advice">
            {t("noise.advice")}
          </p>
        </>
      ) : (
        // Ha a kép is látszik, ugyanazt az állapotot nem írjuk ki kétszer (nincs kapcsolat, nincs impulzusválasz, számolás)
        (ls.kind === "error" || !model.caps.includes(ROOM_SPECTROGRAM_CAP)) && (
          <div className="flex items-center gap-2 text-[12px] text-ink-muted shrink-0" data-testid="noise-list-state" data-state={ls.kind}>
            <span role={ls.kind === "error" ? "alert" : undefined}>
              {ls.kind === "error" || ls.kind === "blocked" || ls.kind === "empty" ? ls.text : t("chart.loading")}
            </span>
            {ls.kind === "error" && ls.onRetry && (
              <button type="button" className="aq-btn" onClick={ls.onRetry} data-testid="noise-list-retry">
                {t("chart.retry")}
              </button>
            )}
          </div>
        )
      )}
      {model.caps.includes(ROOM_SPECTROGRAM_CAP) && (
        <SpectrogramPlot result={spectrogram} resonances={res} state={spec.state} lang={lang} t={t} />
      )}
    </div>
  );
}
