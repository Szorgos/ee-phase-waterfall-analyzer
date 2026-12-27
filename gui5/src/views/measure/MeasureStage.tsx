import { useEffect, useMemo, useState, type ReactNode } from "react";
import { AlertTriangle, CheckCircle2, ChevronDown, ChevronRight, ChevronUp, Info, Loader2, RotateCcw, WifiOff, X } from "lucide-react";
import { PHONE_QUERY, useMediaQuery } from "@/utils/useMediaQuery";
import { curveValues, etcPeakText, extraPathMeters, robustRange } from "@/dsp/roomAnalysis";
import { activeRoomResult } from "@/dsp/roomMath";
import {
  effectiveDisplaySmoothing,
  gridPointsPerOctave,
  smoothingHasEffect,
  smoothSpectrum,
  smoothingToFraction,
  type DisplaySmoothing,
} from "@/dsp/roomSmoothing";
import { phoneNoticeKey, updatedText } from "@/dsp/storedMeasurement";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { lrBassFields, roomCurveSmoothing, useToolsStore, type RoomSmoothing } from "@/store/toolsStore";
import type { SeriesKind } from "@/theme/chartSeries";
import type { AnalysisResultMessage } from "@/ws/protocol";
import { MeasureChart, type ChartState, type ChartWheelZoom } from "@/components/chart/MeasureChart";
import { useChartView } from "@/components/chart/ChartRangeButton";
import type { ChartAxes, Range } from "@/components/chart/chartRange";
import type { ChartSeries, YAxisSpec } from "@/components/chart/chartModel";
import { Card } from "@/components/ui/Card";
import { FreqPlot, StepPlot } from "@/components/dialogs/RoomAnalysisPlots";
import { remoteMicResultText } from "@/components/dialogs/RemoteMicList";
import {
  hasRoomRawCurves,
  hasRoomVerifyCurve,
  ROOM_CURVE_CHART_ID,
  ROOM_CURVE_RANGE_DB,
  RoomCurveCanvas,
} from "@/components/dialogs/RoomCurveCanvas";
import { AcousticsTable } from "@/views/measure/AcousticsTable";
import { DecayAdviceCard } from "@/views/measure/DecayAdviceCard";
import { CommonModeToggle, CommonPhaseBody, commonMetaText, useCommonPhaseState } from "@/views/measure/CommonPhaseView";
import { isPanelOpen, useEffectivePage, useMeasureStore } from "@/views/measure/measureStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import { MeasureViewTabs } from "@/views/measure/MeasureViewTabs";
import { NoiseRingView } from "@/views/measure/NoiseRingView";
import { ResultPage } from "@/views/measure/ResultPage";
import { RoomPlanPage } from "@/views/measure/RoomPlanPage";
import { ArchivePage } from "@/views/measure/ArchivePage";
import { SubAlignPage } from "@/views/measure/SubAlignPage";
import { blockedKey } from "@/views/measure/requestState";
import { SpectrogramView } from "@/views/measure/SpectrogramView";
import { StoredMeasurementNotice } from "@/views/measure/StoredMeasurementNotice";
import { clockText, MULTI_POINT, pageOfView, type ViewPage } from "@/views/measure/measureViews";
import { MeasSummaryList } from "@/views/measure/MeasSummaryList";
import { Waterfall3D } from "@/views/measure/Waterfall3D";
import { retryFailed, useAutoAnalysis } from "@/views/measure/useAutoAnalysis";
import { analysisErrorText, useMeasureModel, useT, type MeasureModel, type T } from "@/views/measure/useMeasureModel";

const CURVE_KIND: Record<string, SeriesKind> = { measured: "measured", min: "minimum", excess: "excess" };
const PHASE_TICKS = [-180, -90, 0, 90, 180];
/** A kiértékelt sáv alsó széle (a mérőjel egy oktávval alatta indul; motor: phase_analysis.hpp kSweepEvalLoHz). */
const RANGE_MIN_HZ = 20;
/**
 * A grafikon kitölti a színpadot (terv 7.1: 1366×768-on legalább 900×380 px, görgetés nélkül).
 * Telefonon (< 768 px) a grafikon fix magas, és a színpad görget: így a jelmagyarázat és a súgósor nem csúszik rá a
 * „Frissítve” sorra (J4 élő próba, H2).
 */
const FILL = {
  heightClass: "flex-1 min-h-[200px] max-md:flex-none max-md:h-[260px]",
  className: "flex-1 min-h-0 max-md:flex-none",
} as const;

function Seg<V extends string>({
  label,
  value,
  options,
  onChange,
  disabled = false,
  title,
}: {
  label: string;
  value: V;
  options: ReadonlyArray<{ v: V; text: string; testId: string; title?: string; disabled?: boolean }>;
  onChange: (v: V) => void;
  disabled?: boolean;
  title?: string;
}) {
  return (
    <div className="aq-seg" role="group" aria-label={label} title={title}>
      {options.map((o) => (
        <button
          key={o.v}
          type="button"
          aria-pressed={value === o.v}
          disabled={disabled || o.disabled}
          title={o.title ?? title}
          onClick={() => onChange(o.v)}
          data-testid={o.testId}
        >
          {o.text}
        </button>
      ))}
    </div>
  );
}

/**
 * A megjelenítési simítás export-megjegyzése (szövegexport `#` sor és kép lábléc). „Nincs” esetén a görbe
 * tényleges rácssűrűségét írja ki (a Frekvenciamenet 24, az FDW 48 pont/oktáv).
 */
function smoothingExportNote(mode: DisplaySmoothing, t: T, freqs: readonly number[]): string {
  if (mode !== "none") return t(`meas.smooth.export.${mode}`);
  const n = Math.round(gridPointsPerOctave(freqs));
  return n > 0 ? t("meas.smooth.export.none", { n }) : t("meas.smooth.export.noneBare");
}

/** U3c: a görbék korrekciós simítása rövid szöveggel („Változó”, „1/3 okt.”) a felirathoz és az exporthoz. */
function correctionSmoothingText(s: RoomSmoothing | null, t: T): string {
  // Fájlból betöltött, simítás nélkül mentett mérésnél nem állítjuk, melyik simítással készült (U3d)
  if (s === null) return t("verify.smoothUnknown");
  return s === "var" ? t("meas.smooth.var") : t("verify.smoothOct", { d: s });
}

/** J4b: megjelenítési simítás választója a frekvencia-csoport nézeteiben (a korrekció simítását nem változtatja). */
function SmoothingControl({
  model,
  phone,
  hasResponseResult,
  hasResponseRaw,
  responseFreqs,
  t,
}: {
  model: MeasureModel;
  phone: boolean;
  hasResponseResult: boolean;
  hasResponseRaw: boolean;
  /** A Frekvenciamenet rácsa: ezen a fokozat, ami nem simít érdemben, tiltott (J4 élő próba, H1). */
  responseFreqs: readonly number[] | null;
  t: T;
}) {
  const m = useMeasureStore();
  const hasVerify = useToolsStore((s) => hasRoomVerifyCurve(s.room.result));
  const roomSmoothing = useToolsStore((s) => roomCurveSmoothing(s.room));
  const { view } = model;
  if (view !== "response" && view !== "fdw" && view !== "phase" && view !== "group_delay") return null;

  const gridFreqs = view === "response" ? responseFreqs : null;
  const grid = gridFreqs ? Math.round(gridPointsPerOctave(gridFreqs)) : 0;
  const tooFine = (v: DisplaySmoothing) => gridFreqs !== null && !smoothingHasEffect(gridFreqs, v);
  const tooFineText = (v: DisplaySmoothing) => t("meas.smooth.tooFine", { d: v, n: grid });
  const shown = gridFreqs ? effectiveDisplaySmoothing(gridFreqs, m.displaySmoothing) : m.displaySmoothing;
  const verifyCorrSmoothing = view === "response" && hasVerify ? correctionSmoothingText(roomSmoothing, t) : null;
  // Zárolt állapotban a kiválasztott gomb a görbék tényleges (korrekciós) simítása, nem a megjelenítési beállítás;
  // ismeretlennél (régi mentett fájl) vagy gomb nélküli fokozatnál (1/1) egyik sincs kiválasztva (U4 élő próba)
  const selected: DisplaySmoothing | "" =
    verifyCorrSmoothing === null
      ? shown
      : roomSmoothing === "var"
        ? "var"
        : roomSmoothing === 3 || roomSmoothing === 6 || roomSmoothing === 12
          ? (String(roomSmoothing) as DisplaySmoothing)
          : "";

  let disabled = false;
  let reason: string | null = null;
  if (view === "phase" || view === "group_delay" || (view === "fdw" && m.fdwPart === "phase")) {
    disabled = true;
    reason = t("meas.smooth.phaseDisabled");
  } else if (view === "response") {
    if (!hasResponseResult) {
      disabled = true;
    } else if (verifyCorrSmoothing !== null) {
      // U3c (3.1): ellenőrző görbe mellett minden görbe a korrekció simításával (a motor csak így küldi)
      disabled = true;
      reason = t("verify.smoothFixed", { s: verifyCorrSmoothing });
    } else if (!hasResponseRaw) {
      disabled = true;
      reason = t("meas.smooth.noRaw");
    } else if (tooFine(m.displaySmoothing)) {
      // A tárolt fokozat ezen a rácson nem hat: a görbe simítás nélkül látszik, és ezt felirat mondja.
      reason = tooFineText(m.displaySmoothing);
    }
  }

  const label = t("meas.smooth.label");
  const hint = t("meas.smooth.hint");
  const noneHint = t("meas.smooth.noneHint");
  const opt = (v: DisplaySmoothing, text: string, testId: string, title?: string) =>
    tooFine(v) ? { v, text, testId, title: tooFineText(v), disabled: true } : { v, text, testId, title };
  const options: ReadonlyArray<{ v: DisplaySmoothing; text: string; testId: string; title?: string; disabled?: boolean }> = [
    opt("none", t("meas.smooth.none"), "meas-smooth-none", noneHint),
    opt("12", "1/12", "meas-smooth-12"),
    opt("6", "1/6", "meas-smooth-6"),
    opt("3", "1/3", "meas-smooth-3"),
    opt("var", t("meas.smooth.var"), "meas-smooth-var"),
  ];

  return (
    <div className="flex flex-wrap items-center gap-1.5" data-testid="meas-smooth-group">
      {phone ? (
        <label className="flex items-center gap-1.5" title={hint}>
          <span className="text-[11px] text-ink-muted">{label}</span>
          <select
            className="aq-select h-[26px] text-[11px]"
            aria-label={label}
            value={selected}
            disabled={disabled}
            title={hint}
            onChange={(e) => m.setPref("displaySmoothing", e.target.value as DisplaySmoothing)}
            data-testid="meas-smooth-select"
          >
            {selected === "" && <option value="">–</option>}
            {options.map((o) => (
              <option key={o.v} value={o.v} title={o.title} disabled={o.disabled}>
                {o.text}
              </option>
            ))}
          </select>
        </label>
      ) : (
        <>
          <span className="text-[11px] text-ink-muted" title={hint}>
            {label}
          </span>
          <Seg<DisplaySmoothing | "">
            label={label}
            value={selected}
            options={options}
            disabled={disabled}
            title={hint}
            onChange={(v) => v !== "" && m.setPref("displaySmoothing", v)}
          />
        </>
      )}
      {reason && (
        <span className="text-[11px] text-ink-muted" data-testid="meas-smooth-reason">
          {reason}
        </span>
      )}
    </div>
  );
}

/** A nézet gyakori kapcsolói a színpad fejlécében (a ritkák az inspektor „Nézet beállításai” részében). */
function ViewToggles({
  model,
  phone,
  hasResponseResult,
  hasResponseRaw,
  responseFreqs,
  t,
}: {
  model: MeasureModel;
  phone: boolean;
  hasResponseResult: boolean;
  hasResponseRaw: boolean;
  responseFreqs: readonly number[] | null;
  t: T;
}) {
  const m = useMeasureStore();
  const smoothing = (
    <SmoothingControl
      model={model}
      phone={phone}
      hasResponseResult={hasResponseResult}
      hasResponseRaw={hasResponseRaw}
      responseFreqs={responseFreqs}
      t={t}
    />
  );
  if (model.view === "response" || model.view === "group_delay") return smoothing;
  if (model.view === "excess_common") return <CommonModeToggle t={t} />;
  if (model.view === "phase")
    return (
      <>
        <Seg
          label={t("room.an.phaseMode")}
          value={m.unwrap ? "u" : "w"}
          options={[
            { v: "w", text: t("room.an.wrapped"), testId: "room-an-wrapped" },
            { v: "u", text: t("room.an.unwrapped"), testId: "room-an-unwrapped" },
          ]}
          onChange={(v) => m.setPref("unwrap", v === "u")}
        />
        {smoothing}
      </>
    );
  if (model.view === "fdw")
    return (
      <>
        <Seg
          label={t("meas.fdwPart")}
          value={m.fdwPart}
          options={[
            { v: "mag", text: t("meas.fdwMag"), testId: "meas-fdw-mag" },
            { v: "phase", text: t("meas.fdwPhase"), testId: "meas-fdw-phase" },
          ]}
          onChange={(v) => m.setPref("fdwPart", v)}
        />
        {smoothing}
      </>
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

  const fdwSmooth: DisplaySmoothing | null = view === "fdw" && m.fdwPart === "mag" ? m.displaySmoothing : null;
  // Az FDW rácsa (1/48 oktáv) a „Nincs” export-megjegyzéséhez.
  let fdwFreqs: readonly number[] = [];
  for (const { res } of results)
    if (res && "f" in res && res.kind === "fdw") {
      fdwFreqs = res.f;
      break;
    }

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
          y: mag ? smoothSpectrum(res.f, res.db, smoothingToFraction(fdwSmooth ?? "var")) : res.ph,
          wrap: !mag,
        });
      }
    }
    return out;
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [sig, view, m.unwrap, m.fdwPart, fdwSmooth, t]);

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
        exportNote={fdwSmooth ? smoothingExportNote(fdwSmooth, t, fdwFreqs) : undefined}
        imageTitle={t(`meas.view.${view}`)}
        cursor={view === "fdw" ? fdwCursor : undefined}
        onCursorChange={view === "fdw" ? setFdwCursor : undefined}
        wheelZoom={wheelZoom}
        {...FILL}
        t={t}
      />
    );
  }

  if (view === "spectrogram") return <SpectrogramView />;
  if (view === "noise") return <NoiseRingView />;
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
  if (view === "csd") return <Waterfall3D wheelZoom={wheelZoom} />;
  if (view === "acoustics") {
    if (res && res.kind === "acoustics")
      return (
        <div className="flex-1 min-h-0 overflow-y-auto flex flex-col gap-3 p-0.5">
          <DecayAdviceCard result={res} colorIndex={colorIndex} t={t} />
          <Card className="shrink-0">
            <AcousticsTable result={res} caption={`${t("meas.view.acoustics")} · ${seriesLabel}`} t={t} />
          </Card>
        </div>
      );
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
        yAxis={{ title: t("chart.axis.level"), unit: "dB", range: [-80, 0], decimals: 1 }}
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
              : single.peaks.map(etcPeakText).join(" · ")}
          </span>
          {single.peaks.some((p) => extraPathMeters(p.t_ms) !== null) && (
            <span className="block" data-testid="room-an-peaks-note">
              {t("room.an.peaksPathNote")}
            </span>
          )}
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
  const text =
    lang === "hu" ? result.human_summary_hu || result.human_summary_en : result.human_summary_en || result.human_summary_hu;
  // K30: a motor összefoglalója a többi kliensnek is kimondja, hogy telefonos mérésből nincs korrekció; itt ugyanezt a
  // bővebb felirat mondja, ezért a rövid sora kimarad
  const summary = text?.replace(/\n• (A telefonos mérés kísérleti|Phone measurement is experimental)[^\n]*/, "");
  // S5-2: ha van bal–jobb kártya az inspektorban, a szinteltérés ott látszik
  const lr = lrBassFields(result) === null && typeof result.lr_level_diff_db === "number" && Math.abs(result.lr_level_diff_db) > 1 ? result.lr_level_diff_db : null;
  // K2: telefonos mikrofonnal készült mérésnél a részletek között látszik az óraeltérés és az út állapota
  const remoteLine = remoteMicResultText(t, result);
  const phoneNotice = phoneNoticeKey(result);
  return (
    <div className="shrink-0 text-[12px] text-ink" data-testid="meas-summary">
      <div className="flex items-start gap-2">
        {summary && <MeasSummaryList text={summary} />}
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
      {phoneNotice && (
        <p className="m-0 mt-1 text-[11px] text-ink-muted" data-testid="meas-phone-low">
          {t(phoneNotice)}
        </p>
      )}
      {open && (
        <div className="mt-1 flex flex-wrap gap-x-4 gap-y-0.5 font-mono text-[11px] text-ink-muted tabular-nums">
          <span>SNR {result.snr_db.toFixed(1)} dB</span>
          {/* N8: a visszatöltött mérés kézzel küldött kalibrációjáról a motor nem ad adatot: ilyenkor nincs állítás */}
          {(result.cal_file || !result.restored) && <span>
            {result.cal_file
              ? t("rw.resultCalUsed", {
                  file: result.cal_angle === 0 || result.cal_angle === 90 ? `${result.cal_file} (${result.cal_angle}°)` : result.cal_file,
                })
              : t("rw.resultCalNone")}
          </span>}
          {remoteLine && <span data-testid="meas-remote-mic">{remoteLine}</span>}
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

/** Még nincs pont: az oldal nézetválasztója, rövid magyarázat és (másodlagos) gomb az első méréshez. */
function EmptyStage({ model, page, split = false, t }: { model: MeasureModel; page: ViewPage; split?: boolean; t: T }) {
  const openModal = useSystemStore((s) => s.openModal);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
  return (
    <div className="aq-meas-col">
    <section className="aq-card aq-meas-card" data-part="main">
      <header className="aq-meas-head">
        <MeasureViewTabs page={page} model={model} split={split} t={t} />
      </header>
      <div className="flex-1 flex items-center justify-center p-6" data-testid="meas-empty">
        <div className="flex flex-col items-center gap-2 text-center max-w-[52ch]">
        <h2 className="m-0 text-[15px] font-semibold text-ink">{t("meas.emptyTitle")}</h2>
        <p className="m-0 text-[12px] text-ink-muted">{t(model.connected ? "meas.emptyText" : "room.an.offline")}</p>
        <StoredMeasurementNotice t={t} />
        {model.connected && (
          <button
            type="button"
            className="aq-btn h-[30px] px-3 text-[12px]"
            onClick={() => {
              setRoomVerifyMode(false);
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
    </section>
    </div>
  );
}

/**
 * F3 színpad: a kiválasztott nézet neve és adatsora, a gyakori kapcsolók, a közös `MeasureChart` a teljes
 * szabad helyen (jelmagyarázattal és kurzorértékkel), alatta az állapotsor („Számolás…”, „Kész · frissítve hh:mm”,
 * hiba „Újra” gombbal). Az elemzéseket a felület magától kéri (egyszerre egyet).
 */
function AnalysisStage({ page }: { page: ViewPage }) {
  const t = useT();
  const model = useMeasureModel();
  useAutoAnalysis(model);
  const phone = useMediaQuery(PHONE_QUERY);
  // J3: asztali Mérés nézetben (nem görgethető színpad) a sima görgő is nagyít; telefonon csak Ctrl+görgő és csippentés.
  const wheelZoom: ChartWheelZoom = phone ? "ctrl" : "plain";
  const result = useToolsStore((s) => s.room.result);
  // A „Korrigált” görbe csak a bekapcsolt javasolt szűrőkkel számol
  const bandOff = useToolsStore((s) => s.room.bandOff);
  const activeResult = useMemo(() => (result ? activeRoomResult(result, bandOff) : null), [result, bandOff]);
  const resultAt = useToolsStore((s) => s.room.resultAt);
  const lang = useAppStore((s) => s.lang);
  const eqMode = useToolsStore((s) => s.room.eqMode);
  const loadedFromFile = useToolsStore((s) => s.room.loadedFromFile);
  const pointsSyncing = useToolsStore((s) => s.room.pointsSyncing);
  const displaySmoothing = useMeasureStore((s) => s.displaySmoothing);
  const hideUnsmoothedHint = useMeasureStore((s) => s.hideUnsmoothedHint);
  const setPref = useMeasureStore((s) => s.setPref);
  const roomSmoothing = useToolsStore((s) => roomCurveSmoothing(s.room));
  const hasResponseRaw = hasRoomRawCurves(result, eqMode);
  // H1: ami a Frekvenciamenet rácsán nem simít érdemben (24 pont/oktávon az 1/12), az „Nincs”-ként jelenik meg.
  const responseFreqs = result && Array.isArray(result.freqs) ? result.freqs : null;
  const responseSmoothing = responseFreqs ? effectiveDisplaySmoothing(responseFreqs, displaySmoothing) : displaySmoothing;
  const { view, requests, entries, connected } = model;
  const common = view === "excess_common";
  // B2b: a Közös fázis nézet állapota (az adatsorhoz; a törzs ugyanezt használja)
  const commonState = useCommonPhaseState(model);

  if (model.points.length === 0 && !result) return <EmptyStage model={model} page={page} t={t} />;

  const total = requests.length;
  const okCount = entries.filter((e) => e?.status === "ok").length;
  const pending =
    entries.some((e) => e?.status === "pending") ||
    (connected && (pointsSyncing || entries.some((e) => !e)));
  const errors = entries.filter((e) => e?.status === "error");
  const anyResult = entries.some((e) => e?.result);
  const lastAt = Math.max(0, ...entries.map((e) => e?.at ?? 0));

  // Mi akadályozza a nézetet? (a szöveg a tényleges okot mondja)
  const blocked = view === "response" ? null : blockedKey(model, MULTI_POINT[view], loadedFromFile);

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
    const at = updatedText(resultAt, Date.now(), lang);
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

  // A vízesés, a spektrogram és az utózengés saját kártyát hoz: ezeknél a fejléc külön, keskeny kártya (kártya nem áll kártyában)
  const ownCards = view === "csd" || view === "spectrogram" || view === "noise" || view === "acoustics";

  const head = (
    <>
      <header className="aq-meas-head">
        <MeasureViewTabs page={page} model={model} t={t} />
        <h2 className="sr-only">{t(`meas.view.${view}`)}</h2>
        <span className="aq-meas-meta" data-testid="meas-meta">
          {common ? commonMetaText(model, commonState, t) : metaText(model, t)}
        </span>
        <div className="ms-auto flex flex-wrap items-center justify-end gap-2">
          <ViewToggles
            model={model}
            phone={phone}
            hasResponseResult={!!result}
            hasResponseRaw={hasResponseRaw}
            responseFreqs={responseFreqs}
            t={t}
          />
        </div>
      </header>

      {!connected && !common && (anyResult || (view === "response" && result)) && (
        <div
          className="flex items-center gap-2 px-2.5 py-1.5 rounded-(--r-ctl) border border-border bg-surface-1 text-[11px] text-ink-muted shrink-0"
          role="status"
          data-testid="meas-offline"
        >
          <WifiOff size={12} aria-hidden="true" />
          <span>{t("meas.offlineStale")}</span>
        </div>
      )}

      <StoredMeasurementNotice t={t} />

      {view === "response" && result && (() => {
        const lowSnr = typeof result.snr_db === "number" && Number.isFinite(result.snr_db) && result.snr_db < 20;
        if (lowSnr) {
          return (
            <div
              className="flex items-center gap-2 px-2.5 py-1.5 rounded-(--r-ctl) border border-border bg-surface-1 text-[11px] text-ink-muted shrink-0"
              role="status"
              data-testid="meas-advice-snr"
            >
              <AlertTriangle size={12} className="shrink-0" aria-hidden="true" />
              <span>{t("meas.advice.lowSnr", { snr: result.snr_db.toFixed(1) })}</span>
            </div>
          );
        }
        const smoothUnlocked = hasResponseRaw && !hasRoomVerifyCurve(result);
        const varWorks = responseFreqs !== null && smoothingHasEffect(responseFreqs, "var");
        if (!hideUnsmoothedHint && smoothUnlocked && responseSmoothing === "none" && varWorks) {
          return (
            <div
              className="flex flex-wrap items-center gap-2 px-2.5 py-1.5 rounded-(--r-ctl) border border-border bg-surface-1 text-[11px] text-ink-muted shrink-0"
              role="status"
              data-testid="meas-advice-smooth"
            >
              <Info size={12} className="shrink-0" aria-hidden="true" />
              <span className="flex-1 min-w-0">{t("meas.advice.unsmoothed")}</span>
              <button
                type="button"
                className="aq-btn shrink-0"
                onClick={() => setPref("displaySmoothing", "var")}
                data-testid="btn-meas-advice-var"
              >
                {t("meas.advice.useVar")}
              </button>
              <button
                type="button"
                className="aq-btn aq-btn-ghost shrink-0"
                aria-label={t("common.close")}
                title={t("common.close")}
                onClick={() => setPref("hideUnsmoothedHint", true)}
                data-testid="btn-meas-advice-close"
              >
                <X size={12} aria-hidden="true" />
              </button>
            </div>
          );
        }
        return null;
      })()}
    </>
  );

  const body =
      view === "response" ? (
        <>
          <ResponseSummary t={t} />
          {result && activeResult ? (
            <RoomCurveCanvas
              result={activeResult}
              eqMode={eqMode}
              displaySmoothing={responseSmoothing}
              exportNote={
                hasRoomVerifyCurve(result)
                  ? t("verify.exportSmoothing", { s: correctionSmoothingText(roomSmoothing, t) })
                  : hasResponseRaw
                    ? smoothingExportNote(responseSmoothing, t, result.freqs)
                    : undefined
              }
              wheelZoom={wheelZoom}
              {...FILL}
            />
          ) : (
            <MeasureChart
              testId="room-curve-canvas"
              label={t("chart.roomCurve")}
              xAxis={{ kind: "logFreq", title: t("chart.axis.freq"), domain: [20, 20000] }}
              yAxis={{ title: t("chart.axis.level"), unit: "dB", range: ROOM_CURVE_RANGE_DB, decimals: 1 }}
              series={[]}
              state={connected ? { kind: "loading" } : { kind: "blocked", text: t("room.an.offline") }}
              wheelZoom={wheelZoom}
              {...FILL}
            />
          )}
        </>
      ) : common ? (
        <CommonPhaseBody model={model} wheelZoom={wheelZoom} t={t} />
      ) : (
        <ViewBody model={model} state={state} wheelZoom={wheelZoom} t={t} />
      );

  const foot = !common && (
    <>
      <ViewNote model={model} t={t} />
      <div className="aq-meas-status" role="status" aria-live="polite" data-testid="meas-status">
        {status}
      </div>
    </>
  );

  return (
    <div className="aq-meas-col" data-testid="meas-stage" data-view={view}>
      {ownCards ? (
        <>
          <section className="aq-card aq-meas-card" data-part="head">
            {head}
            {foot}
          </section>
          {view === "noise" ? <section className="aq-card aq-meas-card" data-part="main">{body}</section> : body}
        </>
      ) : (
        <>
          <section className="aq-card aq-meas-card" data-part="main">
            {head}
            {body}
            {foot}
          </section>
          {/* A terv „kifolyt tea” képe: a görbe alatt a spektrogram, közös frekvenciatengellyel */}
          {view === "response" && result && model.anyIr && <ResponseSpectrogram />}
        </>
      )}
      {phone && <SheetButton model={model} t={t} />}
    </div>
  );
}

const RESPONSE_FULL: Range = [20, 20000];
const RESPONSE_AXES: ChartAxes = { kind: "logFreq", domain: RESPONSE_FULL, yRange: ROOM_CURVE_RANGE_DB, yUnit: "dB" };

/** A Frekvenciamenet alatti spektrogram: a frekvenciatartományát a fölötte álló görbe grafikonja adja (nagyítás, „Tartomány”). */
function ResponseSpectrogram() {
  const x = useChartView(ROOM_CURVE_CHART_ID, RESPONSE_AXES).x ?? RESPONSE_FULL;
  const lo = x[0];
  const hi = x[1];
  const range = useMemo<Range>(() => [lo, hi], [lo, hi]);
  return <SpectrogramView xRange={range} />;
}

/**
 * A Lecsengés oldal (A terv): alapból a spektrogram és a forgatható vízesés egymás mellett, alattuk az ajánlott
 * lecsengés kártyája; a fejléc választójával egy-egy nézet (a „Zaj vagy zengés” és az utózengési idők is) teljes
 * szélességben nyílik. A három összetevő önálló: mindegyik maga kéri az adatát, a motor egyszerre egyet számol.
 */
function DecayPage() {
  const t = useT();
  const model = useMeasureModel();
  const result = useToolsStore((s) => s.room.result);
  const decaySplit = useMeasureStore((s) => s.decaySplit);
  // Egy nézet csak akkor nyílik, ha a motor tudja (különben a modell a Frekvenciamenetre esne vissza)
  if (!decaySplit && pageOfView(model.view) === "decay") return <AnalysisStage page="decay" />;
  if (model.points.length === 0 && !result) return <EmptyStage model={model} page="decay" split={decaySplit} t={t} />;
  return <DecaySplit model={model} t={t} />;
}

function DecaySplit({ model, t }: { model: MeasureModel; t: T }) {
  const phone = useMediaQuery(PHONE_QUERY);
  const acoustics = useMeasureModel("acoustics");
  useAutoAnalysis(acoustics);
  const at = acoustics.entries.findIndex((e) => e?.result?.kind === "acoustics");
  const res = at >= 0 ? acoustics.entries[at]!.result : null;
  return (
    <div className="aq-meas-col" data-testid="meas-decay">
      <section className="aq-card aq-meas-card" data-part="head">
        <header className="aq-meas-head">
          <h2 className="aq-meas-h">{t("meas.decay.title")}</h2>
          <span className="aq-meas-meta" data-testid="meas-meta">
            {metaText(model, t)}
          </span>
          <div className="ms-auto flex min-w-0">
            <MeasureViewTabs page="decay" model={model} split t={t} />
          </div>
        </header>
        <StoredMeasurementNotice t={t} />
      </section>
      <div className="aq-meas-pair">
        <SpectrogramView />
        <Waterfall3D wheelZoom={phone ? "ctrl" : "plain"} />
      </div>
      {res && res.kind === "acoustics" && (
        <DecayAdviceCard result={res} colorIndex={acoustics.requests[at]?.index ?? 0} t={t} />
      )}
      {phone && <SheetButton model={model} t={t} />}
    </div>
  );
}


/**
 * A Mérés színpada négy oldallal (A terv; az oldalválasztó és a lépéssor a fejlécsorban van). „Eredmény”: Előtte /
 * Utána, javaslat, meghallgatás. „Elemzés”: a frekvencia- és az időtartomány nézetei, a Frekvenciamenet alatt a
 * spektrogrammal. „Lecsengés”: spektrogram, vízesés, „Zaj vagy zengés”, utózengési idők. „Szobarajz”: a szoba rajza a
 * számított mélyhang-görbével.
 */
export function MeasureStage() {
  const t = useT();
  const caps = useDspStore((s) => s.caps);
  const page = useEffectivePage(caps);
  // Az oldalsó panel oldalanként csukható (Eredmény, Szobarajz: alapból csukva); a keret gombja ezt váltja
  const panelOpen = useMeasureStore((s) => isPanelOpen(page, s.panelOpen));
  useEffect(() => {
    useInspectorDockStore.getState().setPagePanel({
      open: panelOpen,
      toggle: () => useMeasureStore.getState().setPanelOpen(page, !panelOpen),
    });
  }, [page, panelOpen]);
  useEffect(() => () => useInspectorDockStore.getState().setPagePanel(null), []);

  const phone = useMediaQuery(PHONE_QUERY);
  return (
    <div className="aq-meas" data-testid="meas-pages" data-page={page}>
      {page === "analysis" ? (
        <AnalysisStage page="analysis" />
      ) : page === "decay" ? (
        <DecayPage />
      ) : (
        <div className="aq-meas-page" data-testid={`meas-page-${page}`}>
          {page === "result" ? (
            <ResultPage t={t} wheelZoom={phone ? "ctrl" : "plain"} />
          ) : page === "archive" ? (
            <ArchivePage t={t} wheelZoom={phone ? "ctrl" : "plain"} />
          ) : page === "subalign" ? (
            <SubAlignPage t={t} wheelZoom={phone ? "ctrl" : "plain"} />
          ) : (
            <RoomPlanPage t={t} />
          )}
        </div>
      )}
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
