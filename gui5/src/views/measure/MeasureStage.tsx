import { useMemo, useState, type ReactNode } from "react";
import { AlertTriangle, CheckCircle2, ChevronDown, ChevronRight, ChevronUp, Loader2, RotateCcw, WifiOff } from "lucide-react";
import { PHONE_QUERY, useMediaQuery } from "@/utils/useMediaQuery";
import { curveValues, robustRange } from "@/dsp/roomAnalysis";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import type { SeriesKind } from "@/theme/chartSeries";
import type { AnalysisResultMessage } from "@/ws/protocol";
import { MeasureChart, type ChartState, type ChartWheelZoom } from "@/components/chart/MeasureChart";
import type { ChartSeries, YAxisSpec } from "@/components/chart/chartModel";
import { CsdPlot, FreqPlot, StepPlot } from "@/components/dialogs/RoomAnalysisPlots";
import { RoomCurveCanvas } from "@/components/dialogs/RoomCurveCanvas";
import { AcousticsTable } from "@/views/measure/AcousticsTable";
import { useMeasureStore } from "@/views/measure/measureStore";
import { clockText, MULTI_POINT } from "@/views/measure/measureViews";
import { retryFailed, useAutoAnalysis } from "@/views/measure/useAutoAnalysis";
import { analysisErrorText, useMeasureModel, useT, type MeasureModel, type T } from "@/views/measure/useMeasureModel";

const CURVE_KIND: Record<string, SeriesKind> = { measured: "measured", min: "minimum", excess: "excess" };
const PHASE_TICKS = [-180, -90, 0, 90, 180];
/** A kiértékelt sáv alsó széle (a mérőjel egy oktávval alatta indul; motor: phase_analysis.hpp kSweepEvalLoHz). */
const RANGE_MIN_HZ = 20;
/** A grafikon kitölti a színpadot (terv 7.1: 1366×768-on legalább 900×380 px, görgetés nélkül). */
const FILL = { heightClass: "flex-1 min-h-[240px]", className: "flex-1 min-h-0" } as const;

function Seg<V extends string>({
  label,
  value,
  options,
  onChange,
}: {
  label: string;
  value: V;
  options: ReadonlyArray<{ v: V; text: string; testId: string }>;
  onChange: (v: V) => void;
}) {
  return (
    <div className="aq-seg" role="group" aria-label={label}>
      {options.map((o) => (
        <button key={o.v} type="button" aria-pressed={value === o.v} onClick={() => onChange(o.v)} data-testid={o.testId}>
          {o.text}
        </button>
      ))}
    </div>
  );
}

/** A nézet gyakori kapcsolói a színpad fejlécében (a ritkák az inspektor „Nézet beállításai” részében). */
function ViewToggles({ model, t }: { model: MeasureModel; t: T }) {
  const m = useMeasureStore();
  if (model.view === "phase")
    return (
      <Seg
        label={t("room.an.phaseMode")}
        value={m.unwrap ? "u" : "w"}
        options={[
          { v: "w", text: t("room.an.wrapped"), testId: "room-an-wrapped" },
          { v: "u", text: t("room.an.unwrapped"), testId: "room-an-unwrapped" },
        ]}
        onChange={(v) => m.setPref("unwrap", v === "u")}
      />
    );
  if (model.view === "fdw")
    return (
      <Seg
        label={t("meas.fdwPart")}
        value={m.fdwPart}
        options={[
          { v: "mag", text: t("meas.fdwMag"), testId: "meas-fdw-mag" },
          { v: "phase", text: t("meas.fdwPhase"), testId: "meas-fdw-phase" },
        ]}
        onChange={(v) => m.setPref("fdwPart", v)}
      />
    );
  if (model.view === "acoustics")
    return (
      <Seg
        label={t("room.an.bands")}
        value={m.bands}
        options={[
          { v: "octave", text: t("room.an.bands.octave"), testId: "room-an-bands-octave" },
          { v: "third", text: t("room.an.bands.third"), testId: "room-an-bands-third" },
        ]}
        onChange={(v) => m.setPref("bands", v)}
      />
    );
  return null;
}

/** A nézet adatsora: pontok, csatorna, ablak (csak amit a felület valóban tud). */
function metaText(model: MeasureModel, t: T): string {
  const parts = [t("meas.points", { n: model.points.length })];
  if (model.view !== "response" && model.channels.length > 1) parts.push(t(`room.ir.ch.${model.channel}`));
  if (model.view === "phase" || model.view === "group_delay")
    parts.push(model.params.windowMs === 0 ? t("room.an.window.full") : t("meas.windowMs", { ms: model.params.windowMs }));
  if (model.view === "fdw") parts.push(t("meas.cycles", { n: model.params.cycles }));
  if (!MULTI_POINT[model.view] && model.view !== "response") {
    const id = model.requests[0]?.pointId;
    if (id !== undefined) parts.push(model.pointName(id));
  }
  return parts.join(" · ");
}

/**
 * Az eredmények és a pontnevek azonosítója: csak akkor változik, ha új eredmény érkezik vagy egy pontot átneveznek
 * (a grafikon nem rajzol feleslegesen, pl. a mérés közbeni szintjelző frissülésekor).
 */
function resultSig(model: MeasureModel): string {
  return model.requests
    .map((r, i) => `${r.key}=${model.entries[i]?.result ? model.entries[i]!.req : ""}:${r.index}:${model.pointName(r.pointId)}`)
    .join("|");
}

/** Az összes kért eredményből a nézet grafikonja (vagy táblázata). */
function ViewBody({
  model,
  state,
  wheelZoom,
  t,
}: {
  model: MeasureModel;
  state: ChartState;
  wheelZoom: ChartWheelZoom;
  t: T;
}) {
  const m = useMeasureStore();
  const [fdwCursor, setFdwCursor] = useState<number | null>(null);
  const { view, requests, entries } = model;
  const results = requests.map((r, i) => ({ r, res: entries[i]?.result ?? null }));
  const sig = resultSig(model);
  const stem = `aqulify_room_${view}_${model.channel}`;

  const freqSeries = useMemo<ChartSeries[]>(() => {
    const out: ChartSeries[] = [];
    for (const { r, res } of results) {
      if (!res || !("f" in res)) continue;
      const name = model.pointName(r.pointId);
      if ((view === "phase" || view === "group_delay") && r.curve) {
        const y = curveValues(view, r.curve, res, view === "phase" && m.unwrap);
        if (y)
          out.push({
            id: `p${r.pointId}-${r.curve}`,
            label: `${name} · ${t(`room.an.curve.${r.curve}`)}`,
            colorIndex: r.index,
            kind: CURVE_KIND[r.curve]!,
            x: res.f,
            y,
            wrap: view === "phase" && !m.unwrap,
          });
      } else if (view === "fdw" && res.kind === "fdw") {
        const mag = m.fdwPart === "mag";
        out.push({
          id: `p${r.pointId}-${mag ? "mag" : "ph"}`,
          label: name,
          colorIndex: r.index,
          kind: "measured",
          x: res.f,
          y: mag ? res.db : res.ph,
          wrap: !mag,
        });
      }
    }
    return out;
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [sig, view, m.unwrap, m.fdwPart, t]);

  if (view === "phase" || view === "group_delay" || view === "fdw") {
    const inRange = freqSeries.map((s) => s.y.filter((_, i) => (s.x[i] ?? 0) >= RANGE_MIN_HZ));
    let yAxis: YAxisSpec;
    let label: string;
    let testId: string;
    if (view === "phase") {
      const wrapped = !m.unwrap;
      yAxis = {
        title: t("chart.axis.phase"),
        unit: "°",
        range: wrapped ? [-180, 180] : robustRange(inRange, [-180, 180], 90),
        ticks: wrapped ? PHASE_TICKS : undefined,
        decimals: 1,
        signed: true,
      };
      label = t("room.an.plot.phase");
      testId = "room-phase-canvas";
    } else if (view === "group_delay") {
      yAxis = { title: t("chart.axis.gd"), unit: "ms", range: robustRange(inRange, [-1, 1], 0.5), decimals: 2, signed: true };
      label = t("room.an.plot.gd");
      testId = "room-gd-canvas";
    } else if (m.fdwPart === "mag") {
      yAxis = { title: t("chart.axis.amp"), unit: "dB", range: robustRange(inRange, [-30, 10], 12), decimals: 1, signed: true };
      label = t("room.an.plot.fdwMag");
      testId = "room-fdw-mag-canvas";
    } else {
      yAxis = { title: t("chart.axis.phase"), unit: "°", range: [-180, 180], ticks: PHASE_TICKS, decimals: 1, signed: true };
      label = t("room.an.plot.fdwPhase");
      testId = "room-fdw-phase-canvas";
    }
    return (
      <FreqPlot
        series={freqSeries}
        yAxis={yAxis}
        shadeBelow={RANGE_MIN_HZ}
        label={label}
        testId={testId}
        state={state}
        exportName={stem}
        imageTitle={t(`meas.view.${view}`)}
        cursor={view === "fdw" ? fdwCursor : undefined}
        onCursorChange={view === "fdw" ? setFdwCursor : undefined}
        wheelZoom={wheelZoom}
        {...FILL}
        t={t}
      />
    );
  }

  if (view === "etc") return <EtcMulti model={model} results={results} state={state} stem={stem} wheelZoom={wheelZoom} t={t} />;

  const first = results[0];
  const res: AnalysisResultMessage | null = first?.res ?? null;
  const colorIndex = first?.r.index ?? 0;
  const seriesLabel = first ? model.pointName(first.r.pointId) : "";
  if (view === "step")
    return (
      <StepPlot
        result={res && res.kind === "step" ? res : null}
        label={t("room.an.plot.step")}
        seriesLabel={`${seriesLabel} · ${t("room.an.kind.step")}`}
        colorIndex={colorIndex}
        state={state}
        exportName={stem}
        imageTitle={t(`meas.view.${view}`)}
        wheelZoom={wheelZoom}
        {...FILL}
        t={t}
      />
    );
  if (view === "csd")
    return (
      <CsdPlot
        result={res && res.kind === "csd" ? res : null}
        label={t("room.an.plot.csd")}
        seriesLabel={seriesLabel}
        colorIndex={colorIndex}
        state={state}
        exportName={stem}
        imageTitle={t(`meas.view.${view}`)}
        {...FILL}
        t={t}
      />
    );
  if (view === "acoustics") {
    if (res && res.kind === "acoustics")
      return <AcousticsTable result={res} caption={`${t("meas.view.acoustics")} · ${seriesLabel}`} t={t} />;
    // Számolás, hiba vagy üres állapot: ugyanaz a keret, mint a grafikonoknál
    return (
      <MeasureChart
        testId="room-an-acoustics-chart"
        label={t("meas.view.acoustics")}
        xAxis={{ kind: "logFreq", title: t("chart.axis.freq") }}
        yAxis={{ title: t("meas.view.acoustics"), unit: "s", range: [0, 1], decimals: 2 }}
        series={[]}
        state={state}
        {...FILL}
      />
    );
  }
  return null;
}

/** ETC több ponttal: a csúcsjelölők csak egy látható pontnál (különben összefolynak). */
function EtcMulti({
  model,
  results,
  state,
  stem,
  wheelZoom,
  t,
}: {
  model: MeasureModel;
  results: Array<{ r: MeasureModel["requests"][number]; res: AnalysisResultMessage | null }>;
  state: ChartState;
  stem: string;
  wheelZoom: ChartWheelZoom;
  t: T;
}) {
  const sig = resultSig(model);
  const etc = useMemo(
    () => results.flatMap(({ r, res }) => (res && res.kind === "etc" ? [{ r, res, name: model.pointName(r.pointId) }] : [])),
    // eslint-disable-next-line react-hooks/exhaustive-deps
    [sig]
  );
  const series = useMemo<ChartSeries[]>(
    () =>
      etc.map(({ r, res, name }) => ({
        id: `p${r.pointId}-etc`,
        label: name,
        colorIndex: r.index,
        kind: "measured",
        x: res.db.map((_, i) => res.t0_ms + i * res.dt_ms),
        y: res.db,
      })),
    [etc]
  );
  const single = etc.length === 1 ? etc[0]!.res : null;
  const markers = useMemo(() => (single ? single.peaks.map((p) => ({ x: p.t_ms, y: p.db })) : undefined), [single]);
  return (
    <>
      <MeasureChart
        testId="room-etc-canvas"
        label={t("room.an.plot.etc")}
        xAxis={{ kind: "linTime", title: t("chart.axis.time") }}
        yAxis={{ title: t("chart.axis.level"), unit: "dB", range: [-80, 0], ticks: [0, -20, -40, -60, -80], decimals: 1 }}
        series={series}
        markers={markers}
        state={state}
        exportName={stem}
        imageTitle={t("meas.view.etc")}
        wheelZoom={wheelZoom}
        {...FILL}
      />
      {single && (
        <div className="text-[11px] text-ink-muted shrink-0" data-testid="room-an-peaks">
          <span>{t("room.an.peaks")}: </span>
          <span className="font-mono tabular-nums">
            {single.peaks.length === 0
              ? "–"
              : single.peaks.map((p) => `${(Math.round(p.t_ms * 10) / 10).toFixed(1)} ms ${p.db.toFixed(1)} dB`).join(" · ")}
          </span>
        </div>
      )}
    </>
  );
}

/** A nézet alatti rövid megjegyzés az eredmény számaival (ablak, FDW 1 kHz-en, vízesés-szeletek). */
function ViewNote({ model, t }: { model: MeasureModel; t: T }) {
  const { view, params, entries } = model;
  const res = entries.find((e) => e?.result)?.result ?? null;
  if ((view === "phase" || view === "group_delay") && params.windowMs > 0)
    return (
      <div className="text-[11px] text-ink-muted shrink-0" data-testid="room-an-window-note">
        {t("room.an.windowNote", { ms: params.windowMs, hz: Math.round(1000 / params.windowMs) })}
      </div>
    );
  if (view === "fdw" && res && res.kind === "fdw") {
    let best = 0;
    res.f.forEach((f, i) => {
      if (Math.abs(f - 1000) < Math.abs(res.f[best]! - 1000)) best = i;
    });
    const at1k = res.win_ms[best];
    return (
      <div className="text-[11px] text-ink-muted shrink-0" data-testid="room-an-fdw-note">
        {t("room.an.fdwNote", { n: res.cycles, ms: typeof at1k === "number" ? (Math.round(at1k * 10) / 10).toFixed(1) : "–" })}
      </div>
    );
  }
  if (view === "csd" && res && res.kind === "csd")
    return (
      <div className="text-[11px] text-ink-muted shrink-0" data-testid="room-an-csd-note">
        {t("room.an.csdNote", { n: res.db.length, ms: res.window_ms })}
      </div>
    );
  return null;
}

/** A Frekvenciamenet nézet közérthető összefoglalója, „Részletek” lenyitással. */
function ResponseSummary({ t }: { t: T }) {
  const lang = useAppStore((s) => s.lang);
  const result = useToolsStore((s) => s.room.result);
  const pointCount = useToolsStore((s) => s.room.pointCount);
  const [open, setOpen] = useState(false);
  if (!result) return null;
  const summary =
    lang === "hu" ? result.human_summary_hu || result.human_summary_en : result.human_summary_en || result.human_summary_hu;
  const lr = typeof result.lr_level_diff_db === "number" && Math.abs(result.lr_level_diff_db) > 1 ? result.lr_level_diff_db : null;
  return (
    <div className="shrink-0 text-[12px] text-ink" data-testid="meas-summary">
      <div className="flex items-start gap-2">
        {summary && <p className="m-0 flex-1 min-w-0 line-clamp-2">{summary}</p>}
        <button
          type="button"
          className="aq-btn aq-btn-ghost h-[24px] px-1.5 text-[11px] shrink-0"
          aria-expanded={open}
          onClick={() => setOpen((v) => !v)}
          data-testid="meas-details"
        >
          {open ? <ChevronDown size={12} aria-hidden="true" /> : <ChevronRight size={12} aria-hidden="true" />}
          <span>{t("meas.details")}</span>
        </button>
      </div>
      {open && (
        <div className="mt-1 flex flex-wrap gap-x-4 gap-y-0.5 font-mono text-[11px] text-ink-muted tabular-nums">
          <span>SNR {result.snr_db.toFixed(1)} dB</span>
          <span>{result.cal_file ? t("rw.resultCalUsed", { file: result.cal_file }) : t("rw.resultCalNone")}</span>
          <span>{t("rw.pointCount", { n: pointCount })}</span>
          {lr !== null && (
            <span>
              {lr > 0 ? t("rw.lrDiffRight", { db: Math.abs(lr).toFixed(1) }) : t("rw.lrDiffLeft", { db: Math.abs(lr).toFixed(1) })}
            </span>
          )}
        </div>
      )}
    </div>
  );
}

/** Még nincs pont: rövid magyarázat és (másodlagos) gomb az első méréshez. */
function EmptyStage({ model, t }: { model: MeasureModel; t: T }) {
  const openModal = useSystemStore((s) => s.openModal);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  return (
    <div className="flex-1 flex items-center justify-center p-6" data-testid="meas-empty">
      <div className="flex flex-col items-center gap-2 text-center max-w-[52ch]">
        <h2 className="m-0 text-[15px] font-semibold text-ink">{t("meas.emptyTitle")}</h2>
        <p className="m-0 text-[12px] text-ink-muted">{t(model.connected ? "meas.emptyText" : "room.an.offline")}</p>
        {model.connected && (
          <button
            type="button"
            className="aq-btn h-[30px] px-3 text-[12px]"
            onClick={() => {
              setRoomStep(1);
              openModal("roomCorrection");
            }}
            data-testid="btn-meas-empty-new"
          >
            {t("meas.emptyStart")}
          </button>
        )}
      </div>
    </div>
  );
}

/**
 * F3 színpad: a kiválasztott nézet neve és adatsora, a gyakori kapcsolók, a közös `MeasureChart` a teljes
 * szabad helyen (jelmagyarázattal és kurzorértékkel), alatta az állapotsor („Számolás…”, „Kész · frissítve hh:mm”,
 * hiba „Újra” gombbal). Az elemzéseket a felület magától kéri (egyszerre egyet).
 */
export function MeasureStage() {
  const t = useT();
  const model = useMeasureModel();
  useAutoAnalysis(model);
  const phone = useMediaQuery(PHONE_QUERY);
  // J3: asztali Mérés nézetben (nem görgethető színpad) a sima görgő is nagyít; telefonon csak Ctrl+görgő és csippentés.
  const wheelZoom: ChartWheelZoom = phone ? "ctrl" : "plain";
  const result = useToolsStore((s) => s.room.result);
  const resultAt = useToolsStore((s) => s.room.resultAt);
  const eqMode = useToolsStore((s) => s.room.eqMode);
  const loadedFromFile = useToolsStore((s) => s.room.loadedFromFile);
  const pointsSyncing = useToolsStore((s) => s.room.pointsSyncing);
  const { view, requests, entries, connected } = model;

  if (model.points.length === 0 && !result) return <EmptyStage model={model} t={t} />;

  const total = requests.length;
  const okCount = entries.filter((e) => e?.status === "ok").length;
  const pending =
    entries.some((e) => e?.status === "pending") ||
    (connected && (pointsSyncing || entries.some((e) => !e)));
  const errors = entries.filter((e) => e?.status === "error");
  const anyResult = entries.some((e) => e?.result);
  const lastAt = Math.max(0, ...entries.map((e) => e?.at ?? 0));

  // Mi akadályozza a nézetet? (a szöveg a tényleges okot mondja)
  let blocked: string | null = null;
  if (view !== "response" && total === 0)
    blocked = !model.anyIr
      ? loadedFromFile
        ? "room.an.noIrLoaded"
        : "room.an.noIr"
      : MULTI_POINT[view]
        ? "meas.noVisible"
        : "room.an.noIr";
  else if (view !== "response" && !connected && !anyResult) blocked = "room.an.offline";

  const retry = () => retryFailed(model);
  const firstErr = errors[0]?.error ?? null;
  const state: ChartState = blocked
    ? { kind: "blocked", text: t(blocked) }
    : !anyResult && firstErr && !pending
      ? { kind: "error", text: analysisErrorText(t, firstErr), onRetry: connected ? retry : undefined, testId: "room-an-error" }
      : pending
        ? { kind: "loading" }
        : !anyResult
          ? { kind: "empty", text: t("chart.emptyAnalysis") }
          : { kind: "ready" };

  let status: ReactNode = null;
  if (view === "response") {
    const at = clockText(resultAt);
    if (at) status = <span className="text-ink-muted">{t("meas.updated", { time: at })}</span>;
  } else if (!blocked && pending) {
    status = (
      <span className="flex items-center gap-1.5 text-ink-muted">
        <Loader2 size={12} className="animate-spin" aria-hidden="true" />
        {t("meas.counting", { done: okCount, n: total })}
      </span>
    );
  } else if (!blocked && firstErr && anyResult) {
    status = (
      <span className="flex flex-wrap items-center gap-1.5 text-ink" role="alert" data-testid="meas-status-error">
        <AlertTriangle size={12} className="text-danger shrink-0" aria-hidden="true" />
        <span>{t("meas.partialError", { n: errors.length, msg: analysisErrorText(t, firstErr) })}</span>
        {connected && (
          <button type="button" className="aq-btn h-[24px] px-2 text-[11px]" onClick={retry} data-testid="meas-retry">
            <RotateCcw size={12} aria-hidden="true" />
            <span>{t("chart.retry")}</span>
          </button>
        )}
      </span>
    );
  } else if (!blocked && total > 0 && okCount === total) {
    const at = clockText(lastAt);
    status = (
      <span className="flex items-center gap-1.5 text-ink-muted">
        <CheckCircle2 size={12} className="text-ok shrink-0" aria-hidden="true" />
        {at ? t("meas.doneAt", { time: at }) : t("meas.done")}
      </span>
    );
  }

  return (
    <div className="flex flex-col h-full min-h-0 gap-2" data-testid="meas-stage" data-view={view}>
      <header className="flex flex-wrap items-center gap-x-3 gap-y-1.5 shrink-0">
        <h2 className="m-0 text-[14px] font-semibold text-ink">{t(`meas.view.${view}`)}</h2>
        <span className="text-[11px] text-ink-muted tabular-nums" data-testid="meas-meta">
          {metaText(model, t)}
        </span>
        <div className="ms-auto flex items-center gap-2">
          <ViewToggles model={model} t={t} />
        </div>
      </header>

      {!connected && (anyResult || (view === "response" && result)) && (
        <div
          className="flex items-center gap-2 px-2.5 py-1.5 rounded-sm border border-border bg-surface-1 text-[11px] text-ink-muted shrink-0"
          role="status"
          data-testid="meas-offline"
        >
          <WifiOff size={12} aria-hidden="true" />
          <span>{t("meas.offlineStale")}</span>
        </div>
      )}

      {view === "response" ? (
        <>
          <ResponseSummary t={t} />
          {result ? (
            <RoomCurveCanvas result={result} eqMode={eqMode} wheelZoom={wheelZoom} {...FILL} />
          ) : (
            <MeasureChart
              testId="room-curve-canvas"
              label={t("chart.roomCurve")}
              xAxis={{ kind: "logFreq", title: t("chart.axis.freq"), domain: [20, 20000] }}
              yAxis={{ title: t("chart.axis.level"), unit: "dB", range: [-24, 24], decimals: 1 }}
              series={[]}
              state={connected ? { kind: "loading" } : { kind: "blocked", text: t("room.an.offline") }}
              wheelZoom={wheelZoom}
              {...FILL}
            />
          )}
        </>
      ) : (
        <ViewBody model={model} state={state} wheelZoom={wheelZoom} t={t} />
      )}

      <ViewNote model={model} t={t} />

      <div className="min-h-[20px] text-[11px] shrink-0" role="status" aria-live="polite" data-testid="meas-status">
        {status}
      </div>

      {phone && <SheetButton model={model} t={t} />}
    </div>
  );
}

/** Telefonon: a mérések és beállítások (az inspektor) alulról nyíló fiókban; ez a nyitógombja. */
function SheetButton({ model, t }: { model: MeasureModel; t: T }) {
  const open = useAppStore((s) => s.inspectorOpen);
  const toggle = useAppStore((s) => s.toggleInspector);
  return (
    <button
      type="button"
      className="aq-btn w-full h-[34px] text-[12px] shrink-0"
      aria-expanded={open}
      aria-controls="e2-inspector-pane"
      onClick={toggle}
      data-testid="meas-sheet-open"
    >
      <ChevronUp size={14} aria-hidden="true" />
      <span>{t("meas.sheetOpen")}</span>
      <span className="text-ink-muted tabular-nums">· {t("meas.points", { n: model.points.length })}</span>
    </button>
  );
}
