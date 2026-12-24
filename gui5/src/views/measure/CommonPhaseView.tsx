import { useEffect, useMemo, useState, type ReactNode } from "react";
import { AlertTriangle, CheckCircle2, ChevronDown, ChevronRight, Loader2, RotateCcw, WifiOff } from "lucide-react";
import { correctableUnder } from "@/components/chart/correctableLayer";
import { composeUnder, drawHelperLine } from "@/components/chart/phaseSmoothLayer";
import { helperLineMs, PHASE_SMOOTH_CAP, previewGdMs, psViewBand } from "@/dsp/phaseSmooth";
import { useDspStore } from "@/store/dspStore";
import { highlightSpans, phaseSmoothHighlightLayer } from "@/views/measure/phaseSmoothHighlight";
import { MeasureChart, rangeNote, type ChartLayers, type ChartState, type ChartWheelZoom } from "@/components/chart/MeasureChart";
import type { ChartSeries, YAxisSpec } from "@/components/chart/chartModel";
import { HALF_STEP, statusStrip, type StripSegment } from "@/components/chart/statusStrip";
import { robustRange } from "@/dsp/roomAnalysis";
import {
  classifyExcessCommon,
  EXCESS_CONST,
  EXCESS_REQUEST_BAND_LO_HZ,
  excessBandList,
  excessCommonKey,
  excessCommonPointIds,
  excessCommonRequest,
  excessSummary,
  pointNumbers,
  type ExcessBandList,
  type ExcessClassification,
  type ExcessCommonEntry,
  type ExcessSummary,
} from "@/dsp/excessCommon";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { CHANNEL_TOKENS } from "@/theme/chartSeries";
import type { AnalysisExcessCommonResult, MeasurementIrChannel } from "@/ws/protocol";
import {
  cursorStatusText,
  fmtNum,
  rangeText,
  reasonText,
  stateName,
  stripLabel,
  thresholdLabel,
  withoutText,
} from "@/views/measure/excessCommonText";
import { useMeasureStore, type CommonMode } from "@/views/measure/measureStore";
import { clockText } from "@/views/measure/measureViews";
import { analysisErrorText, type MeasureModel, type T } from "@/views/measure/useMeasureModel";

/**
 * B2b: a „Közös fázis” nézet (terv 2–3): a látható, IR-es pontok közös többletfázisa a motor `excess_common`
 * válaszából. Fentről lefelé: sávcsík (javítható / nincs mit javítani / nem javítható / nem vizsgált), a fő
 * grafikon (közös többlet-késleltetés ms-ban vagy többletfázis fokban, a javítható sávokkal), alatta az egyezés (r)
 * grafikonja közös kurzorral, majd a sávlista. A „javítható” mindig a motor `correctable` listája.
 */

/** A fő grafikon és az egyezés grafikon a színpad magasságának kb. 60, illetve 40 %-a (terv 3.2). */
// A blokk nem zsugorodhat a tartalma alá (`min-h-min`): a vászon legkisebb magassága (fő 140 px, egyezés 110 px, terv
// 3.1/4.) és a grafikon alatti sorok (kurzor, súgó, gombok, jelmagyarázat) mindig kiférnek. Ha a hely kevés (pl.
// nyitott sávlistánál), a törzs függőlegesen görget, vízszintesen soha; semmi nem vágódik le.
const MAIN_FILL = { className: "flex-[3] min-h-min", heightClass: "flex-1 min-h-[140px]" } as const;
const R_FILL = { className: "flex-[2] min-h-min", heightClass: "flex-1 min-h-[110px]" } as const;
const R_TICKS = [0, 0.25, 0.5, 0.75, 1];
const MIN_POINTS = EXCESS_CONST.minPoints;

/** A nézet állapota a pontok, a kapcsolat és a tároló bejegyzése szerint (terv 2.3). */
export interface CommonPhaseState {
  /** A közös fázisba számító pontok (látható, IR-es), növekvő azonosító szerint. */
  ids: number[];
  /** B2c: a vizsgált sáv választott felső határa (Hz). */
  bandHi: number;
  /** Az összes IR-es pont (a láthatóságtól függetlenül). */
  irCount: number;
  key: string | null;
  entry: ExcessCommonEntry | undefined;
  /** A megjelenített eredmény: a sajátja, vagy számolás közben a csatorna előző eredménye (halványítva). */
  shown: { result: AnalysisExcessCommonResult; entry: ExcessCommonEntry } | null;
  stale: boolean;
}

/** Csatornaszín (R20-kivétel, 3. döntés): jobb piros, a bal és az egycsatornás kék. */
export function channelPaint(ch: MeasurementIrChannel): { token: string } {
  return { token: ch === "right" ? CHANNEL_TOKENS.right : CHANNEL_TOKENS.left };
}

/** A csatorna legutóbbi kész eredménye (a számolás alatt ez látszik halványítva, R20 „töltés”). */
function latestForChannel(all: Record<string, ExcessCommonEntry>, ch: MeasurementIrChannel): ExcessCommonEntry | null {
  let best: ExcessCommonEntry | null = null;
  for (const e of Object.values(all))
    if (e.request.channel === ch && e.result && (best === null || (e.at ?? 0) > (best.at ?? 0))) best = e;
  return best;
}

export function useCommonPhaseState(model: MeasureModel): CommonPhaseState {
  const hidden = useMeasureStore((s) => s.hiddenPoints);
  const all = useToolsStore((s) => s.room.excessCommon);
  const bandHi = useMeasureStore((s) => s.commonBandHi);
  const ids = excessCommonPointIds(model.points, hidden);
  const irCount = excessCommonPointIds(model.points).length;
  const req = ids.length >= MIN_POINTS ? excessCommonRequest(model.channel, ids, bandHi) : null;
  const key = req ? excessCommonKey(req) : null;
  const entry = key ? all[key] : undefined;
  let shown: CommonPhaseState["shown"] = null;
  if (entry?.result) shown = { result: entry.result, entry };
  else if (entry?.status === "pending" || (!entry && key)) {
    const prev = latestForChannel(all, model.channel);
    if (prev?.result) shown = { result: prev.result, entry: prev };
  }
  return { ids, bandHi, irCount, key, entry, shown, stale: !!shown && shown.entry !== entry };
}

/**
 * Automatikus kérés (terv 2.2): ha a nézet nyitva van, van kapcsolat, nem fut pontlista-szinkron, legalább 3 pont
 * számít, és ehhez a kéréshez még nincs bejegyzés. A hibás bejegyzést nem kéri újra magától (az „Újra” gomb kéri),
 * így például egy `UNAUTHORIZED` nem küldi körbe-körbe.
 */
function useAutoExcessCommon(model: MeasureModel, st: CommonPhaseState): void {
  const pointsSyncing = useToolsStore((s) => s.room.pointsSyncing);
  const request = useToolsStore((s) => s.requestExcessCommon);
  const want = model.connected && !pointsSyncing && st.key !== null && !st.entry;
  useEffect(() => {
    if (!want) return;
    request(model.channel, st.ids, st.bandHi);
    // A kulcs tartalmazza a csatornát, a pontokat és a sávot
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [want, st.key]);
}

/** A hibakód szövege: a közös fázisnál két kódnak saját mondata van (terv 2.3). */
export function excessErrorText(t: T, code: string): string {
  if (code === "UNAUTHORIZED") return t("phase.common.err.unauthorized");
  if (code === "NOT_ENOUGH_POINTS") return t("phase.common.err.notEnough");
  return analysisErrorText(t, code);
}

/** A nézet adatsora: „4 pontból (1, 2, 3, 5) · bal · 50–500 Hz”. */
export function commonMetaText(model: MeasureModel, st: CommonPhaseState, t: T): string {
  const nos = pointNumbers(st.ids, model.points).filter((n): n is number => n !== null);
  const parts = [
    st.ids.length > 0 ? t("phase.common.meta", { n: st.ids.length, list: nos.join(", ") }) : t("meas.points", { n: 0 }),
  ];
  if (model.channels.length > 1) parts.push(t(`room.ir.ch.${model.channel}`));
  const thr = st.shown ? classifyExcessCommon(st.shown.result, st.shown.entry.request).thresholds : null;
  parts.push(
    t("phase.common.bands.range", {
      lo: thr?.bandLoHz ?? EXCESS_REQUEST_BAND_LO_HZ,
      hi: thr?.bandHiHz ?? st.bandHi,
    })
  );
  return parts.join(" · ");
}

/** A fejléc váltója: „Késleltetés (ms) · Fázis (°)” (burkolt / kibontott váltó nincs: a motor kibontva küldi). */
export function CommonModeToggle({ t }: { t: T }) {
  const mode = useMeasureStore((s) => s.commonMode);
  const setPref = useMeasureStore((s) => s.setPref);
  const label = t("phase.common.mode.label");
  const opts: ReadonlyArray<{ v: CommonMode; text: string; testId: string }> = [
    { v: "gd", text: t("phase.common.mode.gd"), testId: "common-mode-gd" },
    { v: "phase", text: t("phase.common.mode.phase"), testId: "common-mode-phase" },
  ];
  return (
    <div className="aq-seg" role="group" aria-label={label} data-testid="common-mode">
      {opts.map((o) => (
        <button
          key={o.v}
          type="button"
          aria-pressed={mode === o.v}
          onClick={() => setPref("commonMode", o.v)}
          data-testid={o.testId}
        >
          {o.text}
        </button>
      ))}
    </div>
  );
}

/** A sávcsík szakaszai: a sávlista sorai (rácspontos határok fél lépéssel kitolva) és a sávon kívüli rész. */
export function stripSegments(list: ExcessBandList, domain: [number, number], t: T): StripSegment[] {
  const segs: StripSegment[] = list.rows.map((r) => ({
    loHz: r.loHz / HALF_STEP,
    hiHz: r.hiHz * HALF_STEP,
    state: r.state,
    label: stripLabel(r.state, r.code, t),
  }));
  const out = t("phase.common.strip.outside");
  if (domain[0] < list.bandLoHz) segs.unshift({ loHz: domain[0], hiHz: list.bandLoHz / HALF_STEP, state: "outside", label: out });
  if (domain[1] > list.bandHiHz) segs.push({ loHz: list.bandHiHz * HALF_STEP, hiHz: domain[1], state: "outside", label: out });
  return segs;
}

const inside = (v: number | null | undefined, [lo, hi]: readonly [number, number]): v is number =>
  typeof v === "number" && Number.isFinite(v) && v >= lo && v <= hi;

/**
 * A fő grafikon görbéi: a közös görbe (többlet, pontozott, csatornaszín), fázis módban a szórássáv is.
 * A kirajzolt Y-tartományon (`range`) kívüli pontoknál a görbe MEGSZAKAD (`null`): a közös grafikon nagyítatlanul a
 * tengely szélére lapítaná, és az mért adatnak látszana. A szórássáv ott szakad meg, ahol bármelyik széle kilógna.
 * Nagyításnál a közös grafikon nem lapít, hanem a rajzterületre vág, így ott a görbe kilép a keretből.
 * Az export és a táblázat-alap (`res`) teljes marad; csak a rajzolt görbe szakad meg.
 */
export function commonSeries(
  res: AnalysisExcessCommonResult,
  mode: CommonMode,
  n: number,
  t: T,
  range: readonly [number, number]
): ChartSeries[] {
  const paint = channelPaint(res.channel);
  const ch = t(`room.ir.ch.${res.channel}`);
  const ys = mode === "gd" ? res.excess_gd_ms : res.excess_deg;
  const main: ChartSeries = {
    id: "common",
    label: t(mode === "gd" ? "phase.common.legend.gd" : "phase.common.legend.phase", { ch, n }),
    colorIndex: 0,
    kind: "excess",
    paint,
    x: res.freq,
    y: ys.map((v) => (inside(v, range) ? v : null)),
  };
  if (mode === "gd") return [main];
  const spread = res.spread_deg.map((s, i) => {
    const c = res.excess_deg[i];
    return inside(c, range) && typeof s === "number" && inside(c + s, range) && inside(c - s, range) ? s : null;
  });
  return [
    main,
    {
      id: "spread",
      label: t("phase.common.legend.spread"),
      colorIndex: 0,
      kind: "measured",
      paint,
      x: res.freq,
      y: spread,
      band: { center: res.excess_deg },
    },
  ];
}

/**
 * S10-M3: az előnézet görbéje (a mért közös csoportkésés + a beírt szakaszok, RBJ-képlettel). Szaggatott-pontozott
 * („corrected”) vonal a csatorna színével; a tartományon kívül megszakad, mint a mért görbe.
 */
export function previewSeries(
  res: AnalysisExcessCommonResult,
  preview: ReadonlyArray<number | null>,
  t: T,
  range: readonly [number, number]
): ChartSeries {
  return {
    id: "ps-preview",
    label: t("phase.smooth.legend.preview"),
    colorIndex: 0,
    kind: "corrected",
    // Nem a csatornaszín: a mért (pontozott, csatornaszínű) görbétől színben is elválik
    paint: { token: CHANNEL_TOKENS.target },
    x: res.freq,
    y: preview.map((v) => (inside(v, range) ? v : null)),
  };
}

/** A tengely kitágítása az előnézet sávbeli értékeire (a túllógás így látszik, nem vágódik le). */
export function widenForPreview(
  r: [number, number],
  freq: readonly number[],
  preview: ReadonlyArray<number | null>,
  bandLo: number,
  bandHi: number
): [number, number] {
  let [lo, hi] = r;
  preview.forEach((v, i) => {
    const f = freq[i]!;
    if (typeof v !== "number" || !Number.isFinite(v) || f < bandLo / 2 || f > bandHi * 2) return;
    if (v > hi) hi = v + 0.1 * (r[1] - r[0]);
    if (v < lo) lo = v - 0.1 * (r[1] - r[0]);
  });
  return [lo, hi];
}

/** A tengelytartomány a vizsgált sávra illesztve ([sáv alja / 2, 2 · sáv teteje]), hogy a sávon kívüli nagy értékek ne nyomják össze. */
export function commonYRange(
  res: AnalysisExcessCommonResult,
  mode: CommonMode,
  bandLo: number,
  bandHi: number
): [number, number] {
  const inR = (i: number) => res.freq[i]! >= bandLo / 2 && res.freq[i]! <= bandHi * 2;
  if (mode === "gd") {
    const ys = res.excess_gd_ms.filter((_, i) => inR(i));
    // A ±0,2 ms-os sáv mindig látsszon
    return robustRange([ys, [-1.5 * EXCESS_CONST.minGdMs, 1.5 * EXCESS_CONST.minGdMs]], [-1, 1], 0.5);
  }
  const hi: Array<number | null> = [];
  const lo: Array<number | null> = [];
  res.excess_deg.forEach((v, i) => {
    if (!inR(i) || v === null) return;
    const s = res.spread_deg[i];
    hi.push(typeof s === "number" ? v + s : v);
    lo.push(typeof s === "number" ? v - s : v);
  });
  return robustRange([hi, lo], [-180, 180], 30);
}

/** Szöveges export soronként: f, késés, fázis, szórás, r, állapot, ok (terv 3.3). */
export function commonExportText(
  res: AnalysisExcessCommonResult,
  cls: ExcessClassification,
  note: string,
  pointNos: (ids: readonly number[]) => Array<number | null>,
  t: T,
  lang: string,
  range: [number, number] | null = null
): string {
  const num = (v: number | null | undefined, d: number) => (typeof v === "number" && Number.isFinite(v) ? v.toFixed(d) : "nan");
  const head = [
    "# Hz",
    `${t("phase.common.axis.gd")} (ms)`,
    `${t("phase.common.axis.phase")} (°)`,
    `${t("phase.common.legend.spread")} (°)`,
    t("phase.common.axis.r"),
    t("phase.common.col.state"),
    t("phase.common.col.reason"),
  ].join("\t");
  const lines = res.freq.flatMap((f, i) => {
    if (range && (f < range[0] || f > range[1])) return [];
    const c = cls.points[i]!;
    const r = res.coherence[i];
    const gd = res.excess_gd_ms[i];
    const why = reasonText(
      { ...c, r: typeof r === "number" ? r : null, gd: typeof gd === "number" ? Math.abs(gd) : null },
      cls.thresholds,
      pointNos,
      t,
      lang,
      true
    );
    return [
      f.toPrecision(6),
      num(gd, 4),
      num(res.excess_deg[i], 2),
      num(res.spread_deg[i], 2),
      num(r, 4),
      stateName(c.state, t),
      why ?? "",
    ].join("\t");
  });
  const rangeText = range && rangeNote(range, "logFreq", lang, t);
  return [`# ${rangeText ? `${note} · ${rangeText}` : note}`, head, ...lines].join("\n") + "\n";
}

/** Az export első sora és a kép lábléce (terv 3.3). */
export function commonExportNote(
  res: AnalysisExcessCommonResult,
  sum: ExcessSummary,
  pointNos: (ids: readonly number[]) => Array<number | null>,
  t: T,
  lang: string
): string {
  const thr = sum.thresholds;
  const nos = pointNos(sum.pointIds).filter((n): n is number => n !== null);
  let loo: string;
  if (sum.looOk) loo = t("phase.common.loo.ok");
  else {
    const w = sum.looFailIds && sum.looFailIds.length > 0 ? withoutText(pointNos(sum.looFailIds), t) : null;
    loo = w ?? t("phase.common.loo.fail");
  }
  return t("phase.common.exportNote", {
    ch: t(`room.ir.ch.${res.channel}`),
    n: sum.pointCount,
    list: nos.join(", "),
    lo: Math.round(thr.bandLoHz),
    hi: Math.round(thr.bandHiHz),
    cycles: thr.cycles,
    rlo: fmtNum(thr.cohLo, 2, lang),
    rhi: fmtNum(thr.cohHi, 2, lang),
    ms: fmtNum(thr.minGdMs, 1, lang),
    loo,
  });
}

/** Új mérés (0 IR-es pont) vagy a meglévőkhöz hozzáadás (1–2 pont) a mérés párbeszédablakában. */
export function useOpenMeasurement(): (add: boolean) => void {
  const openModal = useSystemStore((s) => s.openModal);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  const prepareNextPoint = useToolsStore((s) => s.prepareNextPoint);
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
  const sweepRunning = useToolsStore((s) => s.room.sweepRunning);
  return (add) => {
    if (!sweepRunning) {
      if (add) prepareNextPoint();
      else {
        setRoomVerifyMode(false);
        setRoomStep(1);
      }
    }
    openModal("roomCorrection");
  };
}

/** A sávlista (terv 3.4): összecsukható, „Sávok (n)” címmel; a tartomány, az állapot és az ok soronként. */
function BandList({
  list,
  cls,
  pointNos,
  t,
  lang,
}: {
  list: ExcessBandList;
  cls: ExcessClassification;
  pointNos: (ids: readonly number[]) => Array<number | null>;
  t: T;
  lang: string;
}) {
  const [open, setOpen] = useState(false);
  return (
    <div className="shrink-0 text-[11px]" data-testid="common-bands">
      <button
        type="button"
        className="aq-btn aq-btn-ghost"
        aria-expanded={open}
        onClick={() => setOpen((v) => !v)}
        data-testid="common-bands-toggle"
      >
        {open ? <ChevronDown size={12} aria-hidden="true" /> : <ChevronRight size={12} aria-hidden="true" />}
        <span>{t("phase.common.bands", { n: list.rows.length })}</span>
      </button>
      {open && (
        <div className="overflow-x-hidden">
          <table className="w-full table-fixed border-collapse" data-testid="common-bands-table">
            <caption className="sr-only">{t("phase.common.bands", { n: list.rows.length })}</caption>
            <thead className="text-ink-muted">
              <tr>
                <th scope="col" className="w-[34%] px-1.5 py-0.5 text-left font-normal">
                  {t("phase.common.bands.colRange")}
                </th>
                <th scope="col" className="w-[22%] px-1.5 py-0.5 text-left font-normal">
                  {t("phase.common.col.state")}
                </th>
                <th scope="col" className="px-1.5 py-0.5 text-left font-normal">
                  {t("phase.common.col.reason")}
                </th>
              </tr>
            </thead>
            <tbody>
              {list.rows.map((r, i) => (
                <tr key={i} className="border-t border-border align-top" data-testid={`common-band-${i}`} data-state={r.state}>
                  <td className="px-1.5 py-0.5 font-mono tabular-nums">{rangeText(r, t, lang)}</td>
                  <td className="px-1.5 py-0.5">{stateName(r.state, t)}</td>
                  <td className="px-1.5 py-0.5 break-words">
                    {reasonText({ ...r, r: r.minR, gd: r.maxAbsGdMs }, cls.thresholds, pointNos, t, lang) ?? "–"}
                  </td>
                </tr>
              ))}
              <tr className="border-t border-border align-top" data-testid="common-band-outside" data-state="outside">
                <td className="px-1.5 py-0.5 font-mono tabular-nums">
                  {t("phase.common.bands.outside", { lo: Math.round(list.bandLoHz), hi: Math.round(list.bandHiHz) })}
                </td>
                <td className="px-1.5 py-0.5">{stateName("outside", t)}</td>
                <td className="px-1.5 py-0.5">{t("phase.common.why.outside")}</td>
              </tr>
            </tbody>
          </table>
        </div>
      )}
    </div>
  );
}

/** Számolás, kész vagy hiba a grafikon alatt (a meglévő állapotsor mintájára). */
function StatusLine({
  st,
  connected,
  onRetry,
  t,
}: {
  st: CommonPhaseState;
  connected: boolean;
  onRetry: () => void;
  t: T;
}) {
  const e = st.entry;
  let body: ReactNode = null;
  if (e?.status === "pending" || (connected && st.key && !e))
    body = (
      <span className="flex items-center gap-1.5 text-ink-muted">
        <Loader2 size={12} className="animate-spin" aria-hidden="true" />
        {t("phase.common.counting", { n: st.ids.length })}
      </span>
    );
  else if (e?.status === "error" && st.shown)
    body = (
      <span className="flex flex-wrap items-center gap-1.5 text-ink" role="alert" data-testid="common-status-error">
        <AlertTriangle size={12} className="text-danger shrink-0" aria-hidden="true" />
        <span>{excessErrorText(t, e.error ?? "")}</span>
        {connected && (
          <button type="button" className="aq-btn" onClick={onRetry} data-testid="common-retry">
            <RotateCcw size={12} aria-hidden="true" />
            <span>{t("chart.retry")}</span>
          </button>
        )}
      </span>
    );
  else if (e?.status === "ok") {
    const at = clockText(e.at);
    body = (
      <span className="flex items-center gap-1.5 text-ink-muted">
        <CheckCircle2 size={12} className="text-ok shrink-0" aria-hidden="true" />
        {at ? t("meas.doneAt", { time: at }) : t("meas.done")}
      </span>
    );
  }
  return (
    <div className="min-h-[20px] text-[11px] shrink-0" role="status" aria-live="polite" data-testid="meas-status">
      {body}
    </div>
  );
}

/** A Közös fázis nézet törzse: állapotok, sávcsík, fő és egyezés grafikon, sávlista, állapotsor. */
export function CommonPhaseBody({ model, wheelZoom, t }: { model: MeasureModel; wheelZoom: ChartWheelZoom; t: T }) {
  const lang = useAppStore((s) => s.lang);
  const mode = useMeasureStore((s) => s.commonMode);
  const loadedFromFile = useToolsStore((s) => s.room.loadedFromFile);
  const request = useToolsStore((s) => s.requestExcessCommon);
  const openMeasurement = useOpenMeasurement();
  const st = useCommonPhaseState(model);
  useAutoExcessCommon(model, st);
  const [cursor, setCursor] = useState<number | null>(null);
  const { connected } = model;

  const res = st.shown?.result ?? null;
  const pointNos = (ids: readonly number[]) => pointNumbers(ids, model.points);
  const derived = useMemo(() => {
    if (!res || !st.shown) return null;
    const cls = classifyExcessCommon(res, st.shown.entry.request);
    const list = excessBandList(res, cls);
    const sum = excessSummary(res, cls);
    return { cls, list, sum };
    // Az eredmény objektuma új válasznál cserélődik
  }, [res, st.shown]);

  const retry = () => request(model.channel, st.ids, st.bandHi);
  const e = st.entry;
  const pending = e?.status === "pending" || (connected && st.key !== null && !e);

  // A grafikon helyén (terv 2.3)
  let state: ChartState;
  if (st.irCount === 0)
    state =
      loadedFromFile && model.points.length > 0
        ? { kind: "blocked", text: t("phase.common.empty.loaded") }
        : {
            kind: "empty",
            text: t("phase.common.empty.none"),
            action: model.connected
              ? { label: t("phase.common.btn.new"), onClick: () => openMeasurement(false), testId: "common-new" }
              : undefined,
          };
  else if (st.irCount < MIN_POINTS)
    state = {
      kind: "empty",
      text: t("phase.common.empty.few", { n: MIN_POINTS - st.irCount }),
      action: model.connected
        ? { label: t("phase.common.btn.add"), onClick: () => openMeasurement(true), testId: "common-add" }
        : undefined,
    };
  else if (st.ids.length < MIN_POINTS)
    state = { kind: "blocked", text: t("phase.common.empty.hidden", { need: MIN_POINTS, n: st.ids.length }) };
  else if (!res && !connected) state = { kind: "blocked", text: t("room.an.offline") };
  else if (!res && e?.status === "error")
    state = {
      kind: "error",
      text: excessErrorText(t, e.error ?? ""),
      onRetry: connected ? retry : undefined,
      testId: "common-error",
    };
  else if (pending) state = { kind: "loading" };
  else if (!res) state = { kind: "empty", text: t("chart.emptyAnalysis") };
  else state = { kind: "ready" };
  const blockedByPoints = st.ids.length < MIN_POINTS;

  const thr = derived?.cls.thresholds ?? null;
  const bandLo = thr?.bandLoHz ?? EXCESS_REQUEST_BAND_LO_HZ;
  const bandHi = thr?.bandHiHz ?? st.bandHi;
  // A kurzor a vizsgált sáv közepén indul (logaritmikus közép), nem 1 kHz-en, ahol a nézet nem vizsgál
  const shownCursor = cursor ?? Math.round(Math.sqrt(bandLo * bandHi));
  // S10-M3: fázissimítás (csak késleltetés módban): előnézet a beírt szakaszokkal + segédvonal a sáv mért csúcsánál
  const psCap = model.caps.includes(PHASE_SMOOTH_CAP);
  const psCommitted = useDspStore((s) => s.phaseSmooth);
  const psDraft = useDspStore((s) => s.phaseSmoothDraft);
  const psSections = (psDraft ?? psCommitted).sections;
  const ps = useMemo(() => {
    if (!psCap || mode !== "gd" || !res || !derived) return null;
    const band = psViewBand(bandHi);
    const helper = helperLineMs(res, band);
    const preview = psSections.length > 0 ? previewGdMs(res, psSections) : null;
    return { band, helper, preview };
  }, [psCap, mode, res, derived, bandHi, psSections]);

  // A kirajzolt (nagyítatlan) Y-tartomány: a tengely ÉS a görbék megszakítása ugyanebből számol
  const yRange = useMemo<[number, number]>(() => {
    if (!res) return mode === "gd" ? [-1, 1] : [-180, 180];
    const r = commonYRange(res, mode, bandLo, bandHi);
    return ps?.preview ? widenForPreview(r, res.freq, ps.preview, bandLo, bandHi) : r;
  }, [res, mode, bandLo, bandHi, ps]);
  const series = useMemo(() => {
    if (!res || blockedByPoints) return [];
    const out = commonSeries(res, mode, st.shown!.entry.request.pointIds.length, t, yRange);
    if (ps?.preview) out.push(previewSeries(res, ps.preview, t, yRange));
    return out;
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [res, mode, t, blockedByPoints, yRange, ps]);
  const rSeries = useMemo<ChartSeries[]>(
    () =>
      res && !blockedByPoints
        ? [
            {
              id: "r",
              label: t("phase.common.legend.r"),
              colorIndex: 0,
              kind: "measured",
              paint: channelPaint(res.channel),
              x: res.freq,
              y: res.coherence,
            },
          ]
        : [],
    [res, t, blockedByPoints]
  );

  const domain: [number, number] = [EXCESS_CONST.fMinHz, EXCESS_CONST.fMaxHz];
  const showChart = !blockedByPoints && state.kind !== "blocked";

  const mainLayers = useMemo<ChartLayers | undefined>(() => {
    if (!res || !derived) return undefined;
    const base = correctableUnder({
      correctable: res.correctable,
      bandLoHz: bandLo,
      bandHiHz: bandHi,
      noise:
        mode === "gd"
          ? { ms: derived.cls.thresholds.minGdMs, label: t("phase.common.noise", { ms: fmtNum(derived.cls.thresholds.minGdMs, 1, lang) }) }
          : null,
    });
    const helper =
      ps && ps.band && ps.helper !== null
        ? (ctx: CanvasRenderingContext2D, g: Parameters<typeof drawHelperLine>[1]) =>
            drawHelperLine(ctx, g, { ms: ps.helper!, loHz: ps.band![0], hiHz: ps.band![1], label: t("phase.smooth.helper") })
        : null;
    // S10-M3b (vállalt kockázat): a hibás terület sávozása; kivétele: PHASE_SMOOTH_HIGHLIGHT = false
    const hatch =
      ps && ps.preview ? phaseSmoothHighlightLayer(highlightSpans(res, psSections, ps.band)) : null;
    return {
      under: composeUnder(base, hatch, helper),
      strip: statusStrip(stripSegments(derived.list, domain, t)),
    };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [res, derived, mode, t, lang, ps]);
  const rLayers = useMemo<ChartLayers | undefined>(() => {
    if (!res || !derived) return undefined;
    const th = derived.cls.thresholds;
    return {
      under: correctableUnder({
        correctable: res.correctable,
        bandLoHz: bandLo,
        bandHiHz: bandHi,
        threshold: { lo: th.cohLo, hi: th.cohHi, splitHz: th.cohSplitHz, label: thresholdLabel(th, t, lang) },
      }),
    };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [res, derived, t, lang]);

  const yAxis: YAxisSpec = useMemo(
    () =>
      mode === "gd"
        ? {
            title: t("phase.common.axis.gdUnit"),
            unit: "ms",
            range: yRange,
            decimals: 2,
            signed: true,
          }
        : {
            title: t("phase.common.axis.phaseUnit"),
            unit: "°",
            range: yRange,
            decimals: 1,
            signed: true,
          },
    [mode, t, yRange]
  );
  const rAxis: YAxisSpec = useMemo(
    () => ({ title: t("phase.common.axis.r"), unit: "", range: [0, 1], ticks: R_TICKS, decimals: 2 }),
    [t]
  );
  const xAxis = useMemo(() => ({ kind: "logFreq" as const, title: t("chart.axis.freq"), domain }), [t]);

  const note = res && derived ? commonExportNote(res, derived.sum, pointNos, t, lang) : undefined;
  const status = (x: number) => (res && derived ? cursorStatusText(x, res, derived.cls, pointNos, t, lang) : null);
  const chartState: ChartState = state.kind === "ready" && (st.stale || pending) ? { kind: "loading" } : state;

  return (
    <>
      {!connected && res && (
        <div
          className="flex items-center gap-2 px-2.5 py-1.5 rounded-sm border border-border bg-surface-1 text-[11px] text-ink-muted shrink-0"
          role="status"
          data-testid="meas-offline"
        >
          <WifiOff size={12} aria-hidden="true" />
          <span>{t("meas.offlineStale")}</span>
        </div>
      )}
      <div className="flex-1 min-h-0 flex flex-col gap-2 overflow-y-auto overflow-x-hidden" data-testid="common-body">
        <MeasureChart
          testId="common-main-canvas"
          label={t("phase.common.plot.main")}
          xAxis={xAxis}
          yAxis={yAxis}
          series={showChart ? series : []}
          state={chartState}
          layers={mainLayers}
          cursor={shownCursor}
          onCursorChange={setCursor}
          cursorStatus={status}
          exportName={`aqulify_room_excess_common_${res?.channel ?? model.channel}`}
          exportNote={note}
          exportText={res && derived && note ? (range) => commonExportText(res, derived.cls, note, pointNos, t, lang, range) : undefined}
          imageTitle={t("meas.view.excess_common")}
          wheelZoom={wheelZoom}
          {...MAIN_FILL}
        />
        {showChart && res && (
          <MeasureChart
            testId="common-r-canvas"
            label={t("phase.common.plot.r")}
            xAxis={xAxis}
            yAxis={rAxis}
            series={rSeries}
            state={chartState.kind === "loading" ? chartState : { kind: "ready" }}
            layers={rLayers}
            cursor={shownCursor}
            onCursorChange={setCursor}
            cursorStatus={status}
            wheelZoom={wheelZoom}
            {...R_FILL}
          />
        )}
        {/* A sávlista a görgetett törzsben: kinyitva a törzs görget, a grafikonok nem nyomódnak össze */}
        {showChart && derived && <BandList list={derived.list} cls={derived.cls} pointNos={pointNos} t={t} lang={lang} />}
      </div>
      <StatusLine st={st} connected={connected} onRetry={retry} t={t} />
    </>
  );
}
