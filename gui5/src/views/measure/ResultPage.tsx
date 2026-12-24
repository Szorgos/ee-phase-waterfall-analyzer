import { useMemo, useState } from "react";
import { Check, ChevronRight, Ear, SlidersHorizontal } from "lucide-react";
import { ChartRangeButton, useChartView } from "@/components/chart/ChartRangeButton";
import { clipSeries, type ChartAxes } from "@/components/chart/chartRange";
import { MeasureChart, rangeNote, type ChartWheelZoom } from "@/components/chart/MeasureChart";
import { buildExportText, formatX, type ChartSeries, type YAxisSpec } from "@/components/chart/chartModel";
import { isSeriesHidden, useChartPrefs } from "@/components/chart/chartPrefs";
import { hasRoomVerifyCurve } from "@/components/dialogs/RoomCurveCanvas";
import {
  activeRoomResult,
  computeRoomAbMidbandDeltaDb,
  computeRoomPreampDb,
  roomFilterCounts,
} from "@/dsp/roomMath";
import { triggerTextDownload } from "@/dsp/presets";
import { buildDetailedView, parseGuardZones } from "@/dsp/detailedCorrection";
import { buildRoomResultView, resultSides, sideDeviation, type ResultSide, type RoomResultView } from "@/dsp/roomResultView";
import { seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import { useAppStore } from "@/store/appStore";
import { effectiveChoice, useDetailedStore } from "@/store/detailedStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { hasRoomVerifyCap, useToolsStore } from "@/store/toolsStore";
import { CHANNEL_TOKENS, type SeriesPaint } from "@/theme/chartSeries";
import { useMeasureStore } from "@/views/measure/measureStore";
import {
  CautionList,
  CorrectionCards,
  guardLayer,
  ListenTrialBar,
  useDetailedCap,
} from "@/views/measure/CorrectionCards";
import { fmtDb } from "@/views/measure/roomFormat";
import type { T } from "@/views/measure/useMeasureModel";

export { fmtDb };

const COLOR: Record<"left" | "right" | "target", { colorIndex: number; paint: SeriesPaint }> = {
  left: { colorIndex: 0, paint: { token: CHANNEL_TOKENS.left } },
  right: { colorIndex: 1, paint: { token: CHANNEL_TOKENS.right } },
  target: { colorIndex: 5, paint: { token: CHANNEL_TOKENS.target } },
};

/** A két grafikon azonosítója (a rejtett görbék és a táblázat-nézet ezen a néven tárolódik). */
const CHART_ID = { before: "res-before-canvas", after: "res-after-canvas" } as const;
/** A két grafikon tartománya közös: egy görgetés vagy beállítás mindkettőt állítja. */
const RANGE_ID = "res-charts";
const X_DOMAIN: [number, number] = [20, 20000];
const tokenOf = (seriesId: string): string =>
  seriesId === "target" ? CHANNEL_TOKENS.target : seriesId.endsWith("-r") ? CHANNEL_TOKENS.right : CHANNEL_TOKENS.left;

type StepId = "mic" | "level" | "measure" | "correct" | "verify";
const STEPS: readonly StepId[] = ["mic", "level", "measure", "correct", "verify"];

/**
 * A mérés öt lépése felirattal. A kész lépésnél az eredménye is olvasható; a lépés gombja a mérés ablakának megfelelő
 * lépését nyitja (a „Korrekció” maga ez az oldal). Az állapot a tárolt mérésből jön, nem külön nyilvántartásból.
 */
function StepRow({ t }: { t: T }) {
  const openModal = useSystemStore((s) => s.openModal);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
  const result = useToolsStore((s) => s.room.result);
  const pointCount = useToolsStore((s) => s.room.points.length);
  const applied = useToolsStore((s) => s.room.applied);
  const sweepRunning = useToolsStore((s) => s.room.sweepRunning);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const verifyCap = useDspStore((s) => hasRoomVerifyCap(s.caps));

  const measured = !!result || pointCount > 0;
  const verified = hasRoomVerifyCurve(result);
  const done: Record<StepId, boolean> = { mic: measured, level: measured, measure: measured, correct: applied, verify: verified };
  const note: Record<StepId, string | null> = {
    mic: !result || result.restored ? null : t(result.cal_file || result.cal_id ? "res.step.micCal" : "res.step.micNoCal"),
    level: null,
    measure: pointCount > 0 ? t("res.step.points", { n: pointCount }) : null,
    correct: measured ? t(applied ? "res.step.applied" : "res.step.notApplied") : null,
    verify: measured ? t(verified ? "res.step.verified" : "res.step.notVerified") : null,
  };
  const open = (id: StepId) => {
    if (id === "verify") setRoomVerifyMode(true);
    else {
      setRoomVerifyMode(false);
      setRoomStep(id === "mic" ? 1 : id === "level" ? 2 : 3);
    }
    openModal("roomCorrection");
  };
  const disabledWhy = (id: StepId): string | null => {
    if (id === "correct") return null;
    if (!connected) return t("res.step.offline");
    if (sweepRunning) return t("res.step.busy");
    if (id === "verify" && !verifyCap) return t("res.step.noVerify");
    return null;
  };

  return (
    <ol className="aq-res-steps" aria-label={t("res.steps")} data-testid="res-steps">
      {STEPS.map((id, i) => {
        const why = disabledWhy(id);
        const inner = (
          <>
            <span className="aq-res-step-no" aria-hidden="true">
              {done[id] ? <Check size={12} /> : i + 1}
            </span>
            <span className="aq-res-step-text">
              <span className="aq-res-step-name">{t(`res.step.${id}`)}</span>
              {note[id] && <span className="aq-res-step-note">{note[id]}</span>}
            </span>
          </>
        );
        return (
          <li key={id} className="aq-res-step" data-done={done[id] || undefined} data-testid={`res-step-${id}`}>
            {id === "correct" ? (
              <span className="aq-res-step-btn" aria-current="step">
                {inner}
              </span>
            ) : (
              <button
                type="button"
                className="aq-res-step-btn"
                disabled={why !== null}
                title={why ?? undefined}
                onClick={() => open(id)}
                data-testid={`btn-res-step-${id}`}
              >
                {inner}
              </button>
            )}
            {i < STEPS.length - 1 && <ChevronRight size={14} className="aq-res-step-sep" aria-hidden="true" />}
          </li>
        );
      })}
    </ol>
  );
}

function sideSeries(view: RoomResultView, side: ResultSide, part: "before" | "after", t: T): ChartSeries[] {
  const kind: ChartSeries["kind"] = part === "before" ? "measured" : "corrected";
  const out: ChartSeries[] = [];
  const add = (id: string, label: string, color: (typeof COLOR)["left"], y: readonly number[]) =>
    out.push({ id, label, ...color, kind, x: view.freqs, y });
  if (view.single) add(part, t(`res.curve.${part}`), COLOR.left, view.single[part]);
  else {
    if (side !== "right" && view.left) add(`${part}-l`, t(`res.curve.${part}L`), COLOR.left, view.left[part]);
    if (side !== "left" && view.right) add(`${part}-r`, t(`res.curve.${part}R`), COLOR.right, view.right[part]);
  }
  out.push({ id: "target", label: t("res.curve.target"), ...COLOR.target, kind: "target", x: view.freqs, y: view.target });
  return out;
}

/** A két grafikon közös függőleges tartománya: 5 dB-re kerekítve, hogy az Előtte és az Utána összemérhető legyen. */
export function commonRange(view: RoomResultView): [number, number] {
  let lo = Infinity;
  let hi = -Infinity;
  const scan = (y: readonly number[] | undefined) => {
    if (!y) return;
    for (let i = 0; i < y.length; i++) {
      const f = view.freqs[i]!;
      const v = y[i]!;
      if (f < 20 || f > 20000 || !Number.isFinite(v)) continue;
      if (v < lo) lo = v;
      if (v > hi) hi = v;
    }
  };
  for (const c of [view.left, view.right, view.single]) {
    scan(c?.before);
    scan(c?.after);
  }
  scan(view.target);
  if (!Number.isFinite(lo) || !Number.isFinite(hi)) return [-30, 20];
  const a = Math.max(-40, Math.floor((lo - 2) / 5) * 5);
  const b = Math.min(40, Math.ceil((hi + 2) / 5) * 5);
  return b - a >= 20 ? [a, b] : [a, a + 20];
}

/** „Hallgasd meg”: váltás az eredeti és a korrigált hang között (ugyanaz a kapcsoló, mint a panel A/B gombja). */
export function RoomListenBar({ t }: { t: T }) {
  const lang = useAppStore((s) => s.lang);
  const room = useToolsStore((s) => s.room);
  const applied = room.applied;
  // A szintkülönbség becslése az alkalmazáskor bekapcsolt szűrőkkel és az akkori hangerő-tartalékkal
  const deltaDb = useMemo(() => {
    if (!room.result) return 0;
    const preamp =
      room.appliedPreampDb ?? computeRoomPreampDb(activeRoomResult(room.result, room.bandOff), room.eqMode, room.headroomDb);
    return computeRoomAbMidbandDeltaDb(activeRoomResult(room.result, room.appliedBandOff), room.eqMode, preamp);
  }, [room.result, room.bandOff, room.appliedBandOff, room.eqMode, room.headroomDb, room.appliedPreampDb]);
  const abOriginal = useToolsStore((s) => s.room.abOriginal);
  const toggle = useToolsStore((s) => s.toggleRoomAbCompare);
  const pick = (original: boolean) => {
    if (applied && abOriginal !== original) toggle();
  };
  return (
    <section className="aq-res-listen" aria-label={t("res.listen.title")} data-testid="res-listen">
      <span className="aq-res-listen-title">
        <Ear size={15} aria-hidden="true" />
        {t("res.listen.title")}
      </span>
      <div className="aq-seg aq-res-listen-seg" role="group" aria-label={t("res.listen.title")}>
        <button
          type="button"
          aria-pressed={applied && abOriginal}
          disabled={!applied}
          onClick={() => pick(true)}
          data-testid="btn-res-listen-original"
        >
          {t("res.listen.original")}
        </button>
        <button
          type="button"
          aria-pressed={applied && !abOriginal}
          disabled={!applied}
          onClick={() => pick(false)}
          data-testid="btn-res-listen-corrected"
        >
          {t("res.listen.corrected")}
        </button>
      </div>
      <span className="aq-res-listen-note" role="status" data-testid="res-listen-note">
        {!applied
          ? t("res.listen.needApply")
          : room.appliedDetailed
            ? t("res.listen.trial")
          : Math.abs(deltaDb) >= 1.0
            ? t(deltaDb < 0 ? "rw.abQuieterNotice" : "rw.abLouderNotice", { db: fmtDb(Math.abs(deltaDb), lang) })
            : t("res.listen.sameLevel")}
      </span>
    </section>
  );
}

/**
 * G4-1: a Mérés „Eredmény” oldala. Fent a lépéssor és a korrekció ára, alatta Előtte / Utána két egyforma grafikon
 * közös skálával, alattuk a meghallgatás, legalul a javaslat kártyája. „room_detailed” képességű motornál két kártya van
 * (Egyszerű, Részletes); a számok és az „Utána” görbe a kiválasztotté. A beállítás (cél, szűrők, hangerő-tartalék,
 * alkalmazás, mentés) az oldalsó panelen marad; ez az oldal döntéshez kellő adatot mutat, új számítás nélkül.
 */
export function ResultPage({ t, wheelZoom }: { t: T; wheelZoom: ChartWheelZoom }) {
  const lang = useAppStore((s) => s.lang);
  const room = useToolsStore((s) => s.room);
  const setEqOpen = useMeasureStore((s) => s.setEqOpen);
  const setInspectorOpen = useAppStore((s) => s.setInspectorOpen);
  const [side, setSide] = useState<ResultSide>("both");
  // G4-1c: a két grafikonnak egy közös kurzora, eszközsora és jelmagyarázata van
  const [cursor, setCursor] = useState(1000);
  const [imageAsk, setImageAsk] = useState({ before: 0, after: 0 });
  const hidden = useChartPrefs((s) => s.hidden);
  const tables = useChartPrefs((s) => s.table);
  const setTable = useChartPrefs((s) => s.setTable);
  const toggleHidden = useChartPrefs((s) => s.toggleHidden);

  const result = room.result;
  const active = useMemo(() => (result ? activeRoomResult(result, room.bandOff) : null), [result, room.bandOff]);
  const simpleView = useMemo(() => (active ? buildRoomResultView(active, room.eqMode === "split") : null), [active, room.eqMode]);
  // Két kártya csak „room_detailed” motornál; telefonos mérésből nincs korrekció, ott a kártya a korábbi
  const twoCards = useDetailedCap() && result !== null && !seriesUsesPhoneMic(result);
  const detailed = useDetailedStore((s) => s.result);
  const choice = useDetailedStore((s) => effectiveChoice(s, room));
  const detailedOn = twoCards && detailed !== null && choice === "detailed";
  const view = useMemo(
    () => (simpleView && detailedOn && detailed ? (buildDetailedView(simpleView, detailed) ?? simpleView) : simpleView),
    [simpleView, detailedOn, detailed]
  );
  // A két grafikon a védett sávokat a mérésből kapja (a motor csak akkor küldi, ha van ilyen)
  const zones = useMemo(() => parseGuardZones(result?.guard_zones), [result]);
  const guardLabel = t("res.guardLabel");
  const layers = useMemo(() => guardLayer(zones, guardLabel), [zones, guardLabel]);
  const range = useMemo(() => (view ? commonRange(view) : null), [view]);
  const axes: ChartAxes = { kind: "logFreq", domain: X_DOMAIN, yRange: range ?? [-30, 20], yUnit: "dB" };
  const shown = useChartView(RANGE_ID, axes);

  if (!result || !active || !simpleView || !view || !range) {
    return (
      <div className="flex flex-col gap-3 h-full min-h-0" data-testid="res-page">
        <StepRow t={t} />
        <p className="m-0 text-[12px] text-ink-muted" data-testid="res-empty">
          {t("res.empty")}
        </p>
      </div>
    );
  }

  const sides = resultSides(view);
  const dev = sideDeviation(view, side);
  const filters = roomFilterCounts(result, room.eqMode, room.bandOff);
  const phoneSeries = seriesUsesPhoneMic(result);
  const simplePreampDb = computeRoomPreampDb(active, room.eqMode, room.headroomDb);
  const preampDb = detailedOn ? -detailed.gainCostDb : simplePreampDb;
  const openDetails = () => {
    setEqOpen(true);
    setInspectorOpen(true);
  };
  const yAxis: YAxisSpec = { title: t("chart.axis.level"), unit: "dB", range, decimals: 1 };
  const xAxis = { kind: "logFreq" as const, title: t("chart.axis.freq"), domain: X_DOMAIN };
  const series = { before: sideSeries(view, side, "before", t), after: sideSeries(view, side, "after", t) };
  const target = series.before.find((s) => s.id === "target")!;
  const own = (part: "before" | "after") => series[part].filter((s) => s.id !== "target");
  const legendItems: Array<{ s: ChartSeries; charts: string[] }> = [
    ...own("before").map((s) => ({ s, charts: [CHART_ID.before] })),
    ...own("after").map((s) => ({ s, charts: [CHART_ID.after] })),
    { s: target, charts: [CHART_ID.before, CHART_ID.after] },
  ];
  const tableOn = (tables[CHART_ID.before] ?? false) || (tables[CHART_ID.after] ?? false);
  const exportBoth = () => {
    const all = [...own("before"), ...own("after"), target];
    const { cut } = shown;
    const note = t("res.afterNote") + (cut ? ` · ${rangeNote(cut, "logFreq", lang, t)}` : "");
    triggerTextDownload(
      "aqulify_room_before_after.txt",
      buildExportText(cut ? clipSeries(all, cut) : all, "logFreq", xAxis.title, yAxis.title, note)
    );
  };
  const chart = (part: "before" | "after") => (
    <div className="aq-res-chart" data-testid={`res-chart-${part}`}>
      <h3 className="aq-res-chart-title">{t(`res.${part}`)}</h3>
      <MeasureChart
        testId={CHART_ID[part]}
        rangeId={RANGE_ID}
        label={t(`res.${part}`)}
        xAxis={xAxis}
        yAxis={yAxis}
        series={series[part]}
        legend={false}
        cursor={cursor}
        onCursorChange={setCursor}
        imageRequest={imageAsk[part]}
        exportName={`aqulify_room_${part}`}
        exportNote={part === "after" ? t("res.afterNote") : undefined}
        layers={layers}
        wheelZoom={wheelZoom}
        heightClass="h-[230px]"
      />
    </div>
  );

  return (
    <div className="aq-res-page" data-testid="res-page" lang={lang}>
      <StepRow t={t} />

      <div className="aq-res-top">
        {dev && (
          <p className="aq-res-dev" data-testid="res-deviation">
            <span className="aq-res-dev-label">{t("res.dev")}</span>
            <span className="aq-res-dev-num">
              {fmtDb(dev.before, lang)} dB <ChevronRight size={18} aria-hidden="true" /> <b>{fmtDb(dev.after, lang)} dB</b>
            </span>
            <span className="aq-res-hint">{t("res.devHint", { lo: Math.round(view.bandLo) })}</span>
          </p>
        )}
        <p className="aq-res-cost" data-testid="res-cost">
          <strong>{preampDb < -0.05 ? t("res.cost", { db: fmtDb(Math.abs(preampDb), lang) }) : t("res.costNone")}</strong>
          <span>{t(detailedOn ? "res.det.costHint" : preampDb < -0.05 ? "res.costHint" : "res.costNoneHint")}</span>
        </p>
        {sides.length > 0 && (
          <div className="aq-seg" role="group" aria-label={t("res.side.label")} data-testid="res-side">
            {sides.map((s) => (
              <button
                key={s}
                type="button"
                aria-pressed={side === s}
                onClick={() => setSide(s)}
                data-testid={`btn-res-side-${s}`}
              >
                {t(`res.side.${s}`)}
              </button>
            ))}
          </div>
        )}
      </div>

      <div className="aq-res-charts">
        {chart("before")}
        {chart("after")}
      </div>
      <div className="aq-res-tools" data-testid="res-tools">
        <span className="aq-res-cursor" data-testid="res-cursor">
          {t("chart.cursor", { x: formatX(cursor, "logFreq", lang) })}
        </span>
        <div className="aq-res-legend" role="group" aria-label={t("res.legend")} data-testid="res-legend">
          {legendItems.map(({ s, charts }) => {
            const off = charts.every((c) => isSeriesHidden(hidden, c, s.id));
            return (
              <label key={s.id} className="aq-res-legend-item">
                <input
                  type="checkbox"
                  checked={!off}
                  onChange={() => charts.forEach((c) => isSeriesHidden(hidden, c, s.id) === off && toggleHidden(c, s.id))}
                  data-testid={`res-legend-${s.id}`}
                />
                <span
                  className="aq-res-swatch"
                  data-kind={s.kind}
                  style={{ borderTopColor: `var(${tokenOf(s.id)})` }}
                  aria-hidden="true"
                />
                <span>{s.label}</span>
              </label>
            );
          })}
        </div>
        <div className="aq-res-actions">
          <ChartRangeButton
            chartId={RANGE_ID}
            testId="res"
            axes={axes}
            xTitle={xAxis.title}
            yTitle={yAxis.title}
            series={legendItems.flatMap(({ s, charts }) => (charts.every((c) => isSeriesHidden(hidden, c, s.id)) ? [] : [s]))}
            className="aq-btn aq-btn-ghost aq-res-tool-btn"
            t={t}
          />
          <button
            type="button"
            className="aq-btn aq-btn-ghost aq-res-tool-btn"
            aria-pressed={tableOn}
            onClick={() => {
              setTable(CHART_ID.before, !tableOn);
              setTable(CHART_ID.after, !tableOn);
            }}
            data-testid="btn-res-table"
          >
            {t("chart.table")}
          </button>
          <button type="button" className="aq-btn aq-btn-ghost aq-res-tool-btn" onClick={exportBoth} data-testid="btn-res-export">
            {t("chart.export")}
          </button>
          {(["before", "after"] as const).map((part) => (
            <button
              key={part}
              type="button"
              className="aq-btn aq-btn-ghost aq-res-tool-btn"
              onClick={() => setImageAsk((a) => ({ ...a, [part]: a[part] + 1 }))}
              data-testid={`btn-res-image-${part}`}
            >
              {t("chart.image")}: {t(`res.${part}`)}
            </button>
          ))}
        </div>
      </div>
      <p className="aq-res-hint" data-testid="res-scale-note">
        {t("res.sameScale")}
      </p>

      {twoCards && (
        <CorrectionCards
          t={t}
          simpleView={simpleView}
          simpleCostDb={Math.max(0, -simplePreampDb)}
          simpleFilters={filters}
          onDetails={openDetails}
        />
      )}
      {twoCards && detailed ? <ListenTrialBar t={t} /> : <RoomListenBar t={t} />}
      <CautionList t={t} zones={zones} result={result} detailedDips={detailedOn ? detailed.skippedDips : null} />

      {!twoCards && <section className="aq-res-card" data-testid="res-card-simple">
        <div className="aq-res-card-head">
          <h3 className="aq-res-card-title">{t("res.simple.title")}</h3>
          <span className="aq-res-card-sub" data-testid="res-simple-filters">
            {phoneSeries ? t("res.simple.phone") : t("res.simple.filters", { on: filters.on, total: filters.total })}
          </span>
        </div>
        <button
          type="button"
          className="aq-btn aq-res-details-btn"
          onClick={openDetails}
          data-testid="btn-res-details"
        >
          <SlidersHorizontal size={13} aria-hidden="true" />
          <span>{t("res.simple.details")}</span>
        </button>
      </section>}
    </div>
  );
}
