import { useMemo, useState } from "react";
import { ArrowRight, Ear, SlidersHorizontal } from "lucide-react";
import { ReasonButton } from "@/components/ReasonButton";
import { ChartRangeButton, useChartView } from "@/components/chart/ChartRangeButton";
import { clipSeries, type ChartAxes } from "@/components/chart/chartRange";
import { MeasureChart, rangeNote, uiColor, type ChartLayers, type ChartWheelZoom } from "@/components/chart/MeasureChart";
import { buildExportText, formatX, type ChartSeries, type YAxisSpec } from "@/components/chart/chartModel";
import { isSeriesHidden, useChartPrefs } from "@/components/chart/chartPrefs";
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
import { applySubsonicToCurve, speakerLowCutoffHz, subsonicWarnLevel } from "@/dsp/subsonic";
import { useAppStore } from "@/store/appStore";
import { effectiveChoice, useDetailedStore } from "@/store/detailedStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { CHANNEL_TOKENS, type SeriesPaint } from "@/theme/chartSeries";
import { effectiveSubsonicChartState, useMeasureStore } from "@/views/measure/measureStore";
import {
  CautionList,
  CorrectionCards,
  guardLayer,
  ListenTrialBar,
  useDetailedCap,
} from "@/views/measure/CorrectionCards";
import { LrAlignStrip } from "@/views/measure/LrAlignStrip";
import { RoomApplyRow } from "@/views/measure/roomApply";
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

function sideSeries(
  view: RoomResultView,
  side: ResultSide,
  part: "before" | "after",
  t: T,
  subsonicHz = 0
): ChartSeries[] {
  const out: ChartSeries[] = [];
  if (part === "after" && subsonicHz > 0) {
    // Előnézet vagy aktív mélyvágás: erősen a mélyvágásos görbe, halványan szaggatottan a nélküle számolt
    const addSub = (id: string, noSubId: string, label: string, noSubLabel: string, color: (typeof COLOR)["left"], y: readonly number[]) => {
      out.push({ id: noSubId, label: noSubLabel, ...color, kind: "modelled", alpha: 0.42, x: view.freqs, y });
      out.push({ id, label, ...color, kind: "measured", x: view.freqs, y: applySubsonicToCurve(view.freqs, y, subsonicHz) });
    };
    if (view.single) {
      addSub("after", "after-nosub", t("res.curve.afterSub", { hz: subsonicHz }), t("res.curve.afterNoSub"), COLOR.left, view.single.after);
    } else {
      if (side !== "right" && view.left) {
        addSub("after-l", "after-nosub-l", t("res.curve.afterSubL", { hz: subsonicHz }), t("res.curve.afterNoSubL"), COLOR.left, view.left.after);
      }
      if (side !== "left" && view.right) {
        addSub("after-r", "after-nosub-r", t("res.curve.afterSubR", { hz: subsonicHz }), t("res.curve.afterNoSubR"), COLOR.right, view.right.after);
      }
    }
    out.push({ id: "target", label: t("res.curve.target"), ...COLOR.target, kind: "target", x: view.freqs, y: view.target });
    return out;
  }
  const kind: ChartSeries["kind"] = part === "before" ? "measured" : "corrected";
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

/** Függőleges vágási jelölővonal és címke az „Utána” grafikonon (csak előnézetnél vagy szóló mélyvágásnál). */
function subsonicMarkerLayer(hz: number, warn: boolean): ChartLayers | undefined {
  if (!(hz > 0)) return undefined;
  return {
    under: (ctx, g) => {
      if (hz < g.domain[0] || hz > g.domain[1]) return;
      const x = Math.round(g.xOf(hz)) + 0.5;
      const stroke = uiColor(g.colors, warn ? "--warn" : "--accent-text");
      const textCol = uiColor(g.colors, warn ? "--warn-text" : "--accent-text");
      ctx.save();
      ctx.strokeStyle = stroke;
      ctx.lineWidth = 1.6;
      ctx.setLineDash([4, 3]);
      ctx.beginPath();
      ctx.moveTo(x, g.plot.t);
      ctx.lineTo(x, g.plot.t + g.plot.h);
      ctx.stroke();
      ctx.setLineDash([]);
      const label = `${hz} Hz`;
      ctx.font = "600 10px monospace";
      const tw = ctx.measureText(label).width;
      const padX = 6;
      const bw = tw + padX * 2;
      const bh = 18;
      const bx = Math.min(g.plot.l + g.plot.w - bw - 4, Math.max(g.plot.l + 4, x + 5));
      const by = g.plot.t + 5;
      ctx.fillStyle = g.colors.bg;
      ctx.beginPath();
      ctx.roundRect?.(bx, by, bw, bh, 9);
      if (!ctx.roundRect) ctx.rect(bx, by, bw, bh);
      ctx.fill();
      ctx.strokeStyle = stroke;
      ctx.lineWidth = 1;
      ctx.stroke();
      ctx.fillStyle = textCol;
      ctx.textAlign = "center";
      ctx.textBaseline = "middle";
      ctx.fillText(label, bx + bw / 2, by + bh / 2 + 0.5);
      ctx.restore();
    },
  };
}

function combineLayers(a?: ChartLayers, b?: ChartLayers): ChartLayers | undefined {
  if (!a) return b;
  if (!b) return a;
  return {
    under:
      a.under || b.under
        ? (ctx, g) => {
            a.under?.(ctx, g);
            b.under?.(ctx, g);
          }
        : undefined,
    strip: a.strip ?? b.strip,
  };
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
  const subsonicEngineHz = useDspStore((s) => s.subsonicEngineHz);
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
        <ReasonButton
          aria-pressed={applied && abOriginal}
          reason={!applied ? t("why.applyFirst") : null}
          onClick={() => pick(true)}
          data-testid="btn-res-listen-original"
        >
          {t("res.listen.original")}
        </ReasonButton>
        <ReasonButton
          aria-pressed={applied && !abOriginal}
          reason={!applied ? t("why.applyFirst") : null}
          onClick={() => pick(false)}
          data-testid="btn-res-listen-corrected"
        >
          {t("res.listen.corrected")}
        </ReasonButton>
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
      {(subsonicEngineHz ?? 0) > 0 && (
        <span className="aq-res-listen-sub" data-testid="res-listen-subsonic">
          {t("res.listen.subsonicBoth")}
        </span>
      )}
      <RoomApplyRow t={t} />
    </section>
  );
}

/**
 * A Mérés „Eredmény” oldala (A terv). Felső kártya: az átlagos eltérés nagy száma és a korrekció ára, alatta Előtte /
 * Utána két egyforma grafikon közös skálával. Alsó sor: a javaslat kártyái, mellettük a meghallgatás. „room_detailed” képességű motornál két kártya van
 * (Egyszerű, Részletes); a számok és az „Utána” görbe a kiválasztotté. A beállítás (cél, szűrők, hangerő-tartalék,
 * alkalmazás, mentés) az oldalsó panelen marad; ez az oldal döntéshez kellő adatot mutat, új számítás nélkül.
 */
export function ResultPage({ t, wheelZoom }: { t: T; wheelZoom: ChartWheelZoom }) {
  const lang = useAppStore((s) => s.lang);
  const room = useToolsStore((s) => s.room);
  const setEqOpen = useMeasureStore((s) => s.setEqOpen);
  const setInspectorOpen = useAppStore((s) => s.setInspectorOpen);
  const setPanelOpen = useMeasureStore((s) => s.setPanelOpen);
  const caps = useDspStore((s) => s.caps);
  const subsonicEngineHz = useDspStore((s) => s.subsonicEngineHz);
  const subsonicSeriesKeyState = useMeasureStore((s) => s.subsonicSeriesKey);
  const subsonicChoiceState = useMeasureStore((s) => s.subsonicChoice);
  const subsonicCustomHzState = useMeasureStore((s) => s.subsonicCustomHz);
  const subsonicCustomOpenState = useMeasureStore((s) => s.subsonicCustomOpen);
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
  const subChart = useMemo(
    () =>
      effectiveSubsonicChartState(
        {
          subsonicSeriesKey: subsonicSeriesKeyState,
          subsonicChoice: subsonicChoiceState,
          subsonicCustomHz: subsonicCustomHzState,
          subsonicCustomOpen: subsonicCustomOpenState,
        },
        result,
        caps,
        subsonicEngineHz
      ),
    [subsonicSeriesKeyState, subsonicChoiceState, subsonicCustomHzState, subsonicCustomOpenState, result, caps, subsonicEngineHz]
  );
  const subWarn = useMemo(
    () => (subChart.hz > 0 ? subsonicWarnLevel(subChart.hz, speakerLowCutoffHz(result)) !== "none" : false),
    [subChart.hz, result]
  );
  const afterLayers = useMemo(
    () => combineLayers(layers, subsonicMarkerLayer(subChart.hz, subWarn)),
    [layers, subChart.hz, subWarn]
  );
  // A függőleges skála a mélyvágás nélküli görbékből számolódik, hogy a mélyvágástól ne ugorjon
  const range = useMemo(() => (view ? commonRange(view) : null), [view]);
  const axes: ChartAxes = { kind: "logFreq", domain: X_DOMAIN, yRange: range ?? [-30, 20], yUnit: "dB" };
  const shown = useChartView(RANGE_ID, axes);

  if (!result || !active || !simpleView || !view || !range) {
    return (
      <div className="aq-res-page" data-testid="res-page">
        <section className="aq-card aq-res-main" data-empty="true">
          <p className="aq-res-empty" data-testid="res-empty">
            {t("res.empty")}
          </p>
        </section>
      </div>
    );
  }

  const sides = resultSides(view);
  const dev = sideDeviation(view, side);
  const filters = roomFilterCounts(result, room.eqMode, room.bandOff);
  const phoneSeries = seriesUsesPhoneMic(result);
  const simplePreampDb = computeRoomPreampDb(active, room.eqMode, room.headroomDb);
  const preampDb = detailedOn ? -detailed.gainCostDb : simplePreampDb;
  // A beállítás az oldalsó panelen van: széles ablakban az oldal becsukott paneljét, keskenyben a fiókot nyitja,
  // a „Szobakorrekció (EQ)” résznél
  const openDetails = () => {
    setEqOpen(true);
    setPanelOpen("result", true);
    setInspectorOpen(true);
    const show = () => document.querySelector<HTMLElement>('[data-testid="meas-sec-eq"]')?.scrollIntoView?.({ block: "start" });
    if (typeof requestAnimationFrame === "function") requestAnimationFrame(show);
    else show();
  };
  const yAxis: YAxisSpec = { title: t("chart.axis.level"), unit: "dB", range, decimals: 1 };
  const xAxis = { kind: "logFreq" as const, title: t("chart.axis.freq"), domain: X_DOMAIN };
  const series = {
    before: sideSeries(view, side, "before", t, 0),
    after: sideSeries(view, side, "after", t, subChart.hz),
  };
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
      <div className="aq-res-chart-head">
        <h3 className="aq-res-chart-title">{t(`res.${part}`)}</h3>
        {dev && (
          <span className="aq-res-chart-avg" data-part={part} data-worse={dev.after > dev.before + 0.05 || undefined} data-testid={`res-avg-${part}`}>
            {t("res.chartAvg", { db: fmtDb(dev[part], lang) })}
          </span>
        )}
      </div>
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
        exportNote={
          part === "after"
            ? subChart.hz > 0
              ? `${t("res.afterNote")} · ${t("res.subsonicExportNote", { hz: subChart.hz })}`
              : t("res.afterNote")
            : undefined
        }
        layers={part === "after" ? afterLayers : layers}
        wheelZoom={wheelZoom}
        heightClass="flex-1 min-h-[190px]"
        className="flex-1 min-h-0"
      />
    </div>
  );

  return (
    <div className="aq-res-page" data-testid="res-page" lang={lang}>
      <section className="aq-card aq-res-main">
      <div className="aq-res-top">
        {dev && (
          <p className="aq-res-dev" data-testid="res-deviation">
            <span className="aq-res-dev-label">{t("res.dev")}</span>
            <span className="aq-res-dev-num">
              {fmtDb(dev.before, lang)} dB <ArrowRight size={18} className="rtl:rotate-180" aria-hidden="true" />{" "}
              <b data-worse={dev.after > dev.before + 0.05 || undefined}>{fmtDb(dev.after, lang)} dB</b>
            </span>
            <span className="aq-res-hint">{t("res.devHint", { lo: Math.round(view.bandLo) })}</span>
            {subChart.hz > 0 && (
              <span className="aq-res-sub-note" data-testid="res-dev-no-sub">
                {t("res.devNoSubsonic")}
              </span>
            )}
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
      </section>

      <LrAlignStrip t={t} />

      {/* A terv alsó sora: a javaslat kártyái, mellettük a meghallgatás */}
      <div className="aq-res-bottom" data-two={twoCards || undefined}>
      {twoCards && (
        <CorrectionCards
          t={t}
          simpleView={simpleView}
          simpleCostDb={Math.max(0, -simplePreampDb)}
          simpleFilters={filters}
          onDetails={openDetails}
        />
      )}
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
      {twoCards && detailed ? <ListenTrialBar t={t} /> : <RoomListenBar t={t} />}
      </div>
      <CautionList t={t} zones={zones} result={result} detailedDips={detailedOn ? detailed.skippedDips : null} />
    </div>
  );
}
