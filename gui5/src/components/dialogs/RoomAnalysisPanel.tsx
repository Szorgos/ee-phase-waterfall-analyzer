import { useState } from "react";
import { AlertTriangle, CheckCircle2, ChevronDown, ChevronRight, Loader2, Play } from "lucide-react";
import { translate } from "@/i18n";
import {
  analysisChannels,
  analysisKey,
  bandLabel,
  curveValues,
  decayText,
  FDW_CYCLES,
  FDW_DEFAULT_CYCLES,
  fixedOrNull,
  kindForCurve,
  PHASE_CURVES,
  PHASE_WINDOWS_MS,
  ROOM_ANALYSIS_CAP,
  ROOM_PHASE_CAP,
  robustRange,
  type AnalysisOptions,
  type PhaseCurve,
  type RoomAnalysisEntry,
} from "@/dsp/roomAnalysis";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import type { AnalysisBand, AnalysisBands, AnalysisKind, AnalysisResultMessage, MeasurementIrChannel } from "@/ws/protocol";
import {
  CsdPlot,
  EtcPlot,
  FreqPlot,
  SERIES_STYLE,
  StepPlot,
  type FreqSeries,
  type PhaseCurveStyle,
} from "@/components/dialogs/RoomAnalysisPlots";

const KINDS: AnalysisKind[] = ["acoustics", "etc", "step", "csd"];
/** R3a fülek (caps „room_phase”); a minimál- és a többletfázis a Fázis és a Csoportkésleltetés fül görbéi. */
const PHASE_TABS: AnalysisKind[] = ["phase", "group_delay", "fdw"];

const CURVE_STYLE: Record<PhaseCurve, PhaseCurveStyle> = { measured: "line", min: "strong", excess: "text" };
const PHASE_TICKS = [-180, -90, 0, 90, 180];
/** A kiértékelt sáv alsó széle (a mérőjel egy oktávval alatta indul; motor: phase_analysis.hpp kSweepEvalLoHz). */
const RANGE_MIN_HZ = 20;

/** A görbe mintája a kapcsológombon (ugyanaz a szín és szaggatás, mint a vásznon). */
function CurveSwatch({ style }: { style: PhaseCurveStyle }) {
  const s = SERIES_STYLE[style];
  return (
    <svg width="18" height="6" aria-hidden="true" className="shrink-0">
      <line
        x1="0"
        y1="3"
        x2="18"
        y2="3"
        stroke={`var(${s.cssVar})`}
        strokeWidth={style === "line" ? 2 : 1.5}
        strokeDasharray={s.dash.length ? s.dash.join(" ") : undefined}
      />
    </svg>
  );
}

const ERROR_KEY: Record<string, string> = {
  IR_NOT_FOUND: "room.an.errNotFound",
  BUSY: "room.an.errBusy",
  INVALID_PARAMS: "room.an.errParams",
  INVALID_KIND: "room.an.errParams",
  UNAUTHORIZED: "rw.errUnauthorized",
  NOT_IMPLEMENTED: "rw.notImplemented",
  ANALYSIS_FAILED: "room.an.errFailed",
  TIMEOUT: "room.an.errTimeout",
  NOT_SENT: "room.an.errNotSent",
};

const DASH = "–";

function Cell({ v, title, align = "right" }: { v: string | null; title?: string; align?: "right" | "left" }) {
  return (
    <td className={`px-2 py-1 font-mono tabular-nums ${align === "right" ? "text-right" : "text-left"}`} title={title}>
      {v ?? DASH}
    </td>
  );
}

function AcousticsRow({
  band,
  label,
  t,
}: {
  band: AnalysisBand;
  label: string;
  t: (key: string, vars?: Record<string, string | number>) => string;
}) {
  const decay = (d: AnalysisBand["edt"]) => {
    const text = decayText(d);
    return <Cell v={text} title={text === null && d ? t(`room.an.st.${d.status}`) : undefined} />;
  };
  return (
    <tr className="border-t border-border" data-testid={`room-an-row-${band.fc ?? "bb"}`}>
      <td className="px-2 py-1 font-mono tabular-nums text-left whitespace-nowrap">
        {label}
        {band.filter_limited && (
          <span className="text-warn-text" title={t("room.an.filterNote")}>
            {" †"}
          </span>
        )}
      </td>
      {decay(band.edt)}
      {decay(band.t20)}
      {decay(band.t30)}
      <Cell v={fixedOrNull(band.c50, 1)} />
      <Cell v={fixedOrNull(band.c80, 1)} />
      <Cell v={fixedOrNull(band.d50, 2)} />
      <Cell v={fixedOrNull(band.ts_ms, 0)} />
    </tr>
  );
}

function AcousticsTable({
  entry,
  t,
}: {
  entry: RoomAnalysisEntry;
  t: (key: string, vars?: Record<string, string | number>) => string;
}) {
  const r = entry.result;
  if (!r || r.kind !== "acoustics") return null;
  const limited = [r.broadband, ...r.items].some((b) => b.filter_limited);
  const inr = fixedOrNull(r.broadband.inr_db, 1);
  return (
    <div className="flex flex-col gap-1.5" data-testid="room-an-acoustics">
      <div className="overflow-x-auto rounded-sm border border-border">
        <table className="w-full text-[11px] border-collapse min-w-[420px]">
          <thead className="bg-surface-1 text-ink-muted">
            <tr>
              <th className="px-2 py-1 text-left font-normal">{t("room.an.col.band")}</th>
              <th className="px-2 py-1 text-right font-normal">EDT (s)</th>
              <th className="px-2 py-1 text-right font-normal">T20 (s)</th>
              <th className="px-2 py-1 text-right font-normal">T30 (s)</th>
              <th className="px-2 py-1 text-right font-normal">C50 (dB)</th>
              <th className="px-2 py-1 text-right font-normal">C80 (dB)</th>
              <th className="px-2 py-1 text-right font-normal">D50</th>
              <th className="px-2 py-1 text-right font-normal">Ts (ms)</th>
            </tr>
          </thead>
          <tbody>
            <AcousticsRow band={r.broadband} label={t("room.an.broadband")} t={t} />
            {r.items.map((b) => (
              <AcousticsRow key={b.fc ?? "x"} band={b} label={bandLabel(b.fc)} t={t} />
            ))}
          </tbody>
        </table>
      </div>
      <div className="text-ink-muted flex flex-col gap-0.5">
        {fixedOrNull(r.onset_ms, 1) !== null && (
          <span>{t("room.an.onset", { ms: fixedOrNull(r.onset_ms, 1) as string })}</span>
        )}
        {inr !== null && <span>{t("room.an.inr", { db: inr })}</span>}
        <span>{t("room.an.dashNote", { dash: DASH })}</span>
        {limited && <span>{t("room.an.filterNote")}</span>}
      </div>
    </div>
  );
}

/**
 * R1: szobaakusztikai elemzések a megtartott impulzusválaszból (utózengés, ETC, lépésválasz, vízesés).
 * Csak akkor kérhető, ha a motor tudja (`state.caps` „room_analysis”), a kapcsolat él és van megtartott IR;
 * ha nem, a felirat megmondja, melyik hiányzik. Minden szám a motor `analysis_result` üzenetéből jön.
 */
export function RoomAnalysisPanel() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const hasCap = useDspStore((s) => s.caps.includes(ROOM_ANALYSIS_CAP));
  const hasPhaseCap = useDspStore((s) => s.caps.includes(ROOM_PHASE_CAP));
  const room = useToolsStore((s) => s.room);
  const request = useToolsStore((s) => s.requestRoomAnalysis);
  const [open, setOpen] = useState(true);
  const [pickPoint, setPickPoint] = useState<number | null>(null);
  const [pickChannel, setPickChannel] = useState<MeasurementIrChannel | null>(null);
  const [pickKind, setKind] = useState<AnalysisKind>("acoustics");
  const [bands, setBands] = useState<AnalysisBands>("octave");
  // R3a: választható görbék nézetenként, fázismód, ablak és FDW-ciklus
  const [phaseCurves, setPhaseCurves] = useState<Record<PhaseCurve, boolean>>({
    measured: true,
    min: true,
    excess: false,
  });
  const [gdCurves, setGdCurves] = useState<Record<PhaseCurve, boolean>>({ measured: true, min: false, excess: false });
  const [unwrap, setUnwrap] = useState(false);
  const [windowMs, setWindowMs] = useState(0);
  const [cycles, setCycles] = useState(FDW_DEFAULT_CYCLES);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const tabs = hasPhaseCap ? [...KINDS, ...PHASE_TABS] : KINDS;
  // Ha a motor (újracsatlakozás után) már nem tudja az R3a-t, a fül visszaáll az alapra.
  const kind: AnalysisKind = tabs.includes(pickKind) ? pickKind : "acoustics";
  const withIr = room.points.map((p, idx) => ({ p, no: idx + 1 })).filter((x) => x.p.has_ir);
  const channels = analysisChannels(room.result?.channel);
  const sel = withIr.find((x) => x.p.id === pickPoint) ?? withIr[0];
  const channel = pickChannel && channels.includes(pickChannel) ? pickChannel : channels[0]!;

  // A fül kérései: az R1 fajtáknál egy, a Fázis / Csoportkésleltetés fülön görbénként egy (a minimál és a többlet
  // eredménye közös a két fülön), az FDW-nél a ciklusszám szerint egy.
  const phaseView = kind === "phase" || kind === "group_delay" ? kind : null;
  const curvesOn = phaseView === "phase" ? phaseCurves : gdCurves;
  const opts: AnalysisOptions = kind === "fdw" ? { cycles } : phaseView ? { windowMs } : {};
  const requests: { kind: AnalysisKind; key: string; curve?: PhaseCurve }[] = !sel
    ? []
    : phaseView
      ? PHASE_CURVES.filter((c) => curvesOn[c]).map((c) => {
          const k = kindForCurve(phaseView, c);
          return { kind: k, key: analysisKey(sel.p.id, channel, k, bands, opts), curve: c };
        })
      : [{ kind, key: analysisKey(sel.p.id, channel, kind, bands, opts) }];
  const entries = requests.map((r) => room.analysis[r.key]);
  const entry: RoomAnalysisEntry | undefined = entries[0];
  const pending = entries.some((e) => e?.status === "pending");
  const allOk = entries.length > 0 && entries.every((e) => e?.status === "ok");
  const anyResult = entries.some((e) => e?.result);

  // Mi akadályozza a kérést? (a felirat a tényleges okot mondja)
  const blocked = !hasCap ? "room.an.noCap" : !connected ? "room.an.offline" : !sel ? "room.an.noIr" : null;

  const result = phaseView ? null : (entry?.result ?? null);
  const errCode = entries.find((e) => e?.status === "error")?.error ?? null;

  const runAll = () => {
    if (!sel) return;
    for (const r of requests) request(sel.p.id, channel, r.kind, bands, opts);
  };

  // R3a: a görbék a már megérkezett eredményekből (a számolás alatt a korábbi eredmény látszik)
  const phaseSeries: FreqSeries[] = [];
  if (phaseView) {
    requests.forEach((r, i) => {
      const res: AnalysisResultMessage | null | undefined = entries[i]?.result;
      const v = r.curve ? curveValues(phaseView, r.curve, res, unwrap) : null;
      if (res && v && "f" in res) phaseSeries.push({ id: r.curve!, f: res.f, v, style: CURVE_STYLE[r.curve!] });
    });
  }
  const phaseWrapped = phaseView === "phase" && !unwrap;
  // A skála a kiértékelt sávból (20 Hz-től): a mérőjel alsó széle alatti kiugrások ne nyomják össze a görbét
  const inRange = phaseSeries.map((s) => s.v.filter((_, i) => (s.f[i] ?? 0) >= RANGE_MIN_HZ));
  const phaseRange: [number, number] =
    phaseView === "phase"
      ? unwrap
        ? robustRange(inRange, [-180, 180], 90)
        : [-180, 180]
      : robustRange(inRange, [-1, 1], 0.5);
  const fdwResult = result && result.kind === "fdw" && kind === "fdw" ? result : null;
  const fdwAt1k = (() => {
    if (!fdwResult) return null;
    let best = 0;
    fdwResult.f.forEach((f, i) => {
      if (Math.abs(f - 1000) < Math.abs(fdwResult.f[best]! - 1000)) best = i;
    });
    return fdwResult.win_ms[best] ?? null;
  })();
  const toggleCurve = (c: PhaseCurve) =>
    phaseView === "phase"
      ? setPhaseCurves((prev) => ({ ...prev, [c]: !prev[c] }))
      : setGdCurves((prev) => ({ ...prev, [c]: !prev[c] }));

  return (
    <div className="rounded-sm border border-border bg-surface-0" data-testid="room-analysis-panel">
      <button
        type="button"
        className="aq-btn aq-btn-ghost w-full justify-start h-[28px] px-2.5 text-[11px]"
        onClick={() => setOpen((v) => !v)}
        aria-expanded={open}
        data-testid="btn-room-an-toggle"
      >
        {open ? <ChevronDown size={13} aria-hidden="true" /> : <ChevronRight size={13} aria-hidden="true" />}
        <span>{t("room.an.title")}</span>
      </button>

      {open && (
        <div className="flex flex-col gap-2 px-2.5 pb-2.5 text-[11px]">
          <div className="text-ink-muted">{t("room.an.hint")}</div>
          {hasPhaseCap && <div className="text-ink-muted">{t("room.an.hintPhase")}</div>}

          {blocked && (
            <div
              className="px-2.5 py-1.5 rounded-sm border border-border bg-surface-1 text-ink-muted"
              role="status"
              data-testid="room-an-blocked"
            >
              {t(blocked)}
            </div>
          )}

          {!blocked && sel && (
            <>
              <div className="flex flex-wrap items-center gap-x-3 gap-y-1.5">
                <label className="flex items-center gap-1.5">
                  <span className="text-ink-muted">{t("room.an.point")}</span>
                  <select
                    className="aq-select"
                    value={sel.p.id}
                    onChange={(e) => setPickPoint(Number(e.target.value))}
                    data-testid="room-an-point"
                  >
                    {withIr.map(({ p, no }) => (
                      <option key={p.id} value={p.id}>
                        #{no}
                      </option>
                    ))}
                  </select>
                </label>
                {channels.length > 1 && (
                  <label className="flex items-center gap-1.5">
                    <span className="text-ink-muted">{t("room.an.channel")}</span>
                    <select
                      className="aq-select"
                      value={channel}
                      onChange={(e) => setPickChannel(e.target.value as MeasurementIrChannel)}
                      data-testid="room-an-channel"
                    >
                      {channels.map((ch) => (
                        <option key={ch} value={ch}>
                          {t(`room.ir.ch.${ch}`)}
                        </option>
                      ))}
                    </select>
                  </label>
                )}
              </div>

              <div role="tablist" aria-label={t("room.an.title")} className="grid grid-cols-2 sm:grid-cols-4 gap-1.5">
                {tabs.map((k) => (
                  <button
                    key={k}
                    type="button"
                    role="tab"
                    aria-selected={kind === k}
                    className={`aq-btn h-[28px] text-[11px] max-sm:[&:last-child:nth-child(odd)]:col-span-2 ${kind === k ? "aq-btn-primary" : ""}`}
                    onClick={() => setKind(k)}
                    data-testid={`room-an-tab-${k}`}
                  >
                    <span className="truncate" title={t(`room.an.kind.${k}`)}>
                      {t(`room.an.kind.${k}`)}
                    </span>
                  </button>
                ))}
              </div>

              <div className="flex flex-wrap items-center gap-x-3 gap-y-1.5">
                {kind === "acoustics" && (
                  <div className="flex items-center gap-1.5" role="group" aria-label={t("room.an.bands")}>
                    <span className="text-ink-muted">{t("room.an.bands")}</span>
                    {(["octave", "third"] as const).map((b) => (
                      <button
                        key={b}
                        type="button"
                        aria-pressed={bands === b}
                        className={`aq-btn h-[26px] w-[96px] text-[11px] ${bands === b ? "aq-btn-primary" : ""}`}
                        onClick={() => setBands(b)}
                        data-testid={`room-an-bands-${b}`}
                      >
                        {t(`room.an.bands.${b}`)}
                      </button>
                    ))}
                  </div>
                )}
                {phaseView && (
                  <div className="flex flex-wrap items-center gap-1.5" role="group" aria-label={t("room.an.curves")}>
                    <span className="text-ink-muted">{t("room.an.curves")}</span>
                    {PHASE_CURVES.map((c) => (
                      <button
                        key={c}
                        type="button"
                        aria-pressed={curvesOn[c]}
                        className={`aq-btn h-[26px] min-w-[112px] px-2.5 whitespace-nowrap text-[11px] ${curvesOn[c] ? "aq-btn-primary" : ""}`}
                        onClick={() => toggleCurve(c)}
                        data-testid={`room-an-curve-${c}`}
                      >
                        <CurveSwatch style={CURVE_STYLE[c]} />
                        <span className="truncate" title={t(`room.an.curve.${c}`)}>
                          {t(`room.an.curve.${c}`)}
                        </span>
                      </button>
                    ))}
                  </div>
                )}
                {phaseView === "phase" && (
                  <div className="flex items-center gap-1.5" role="group" aria-label={t("room.an.phaseMode")}>
                    {([false, true] as const).map((u) => (
                      <button
                        key={String(u)}
                        type="button"
                        aria-pressed={unwrap === u}
                        className={`aq-btn h-[26px] w-[96px] text-[11px] ${unwrap === u ? "aq-btn-primary" : ""}`}
                        onClick={() => setUnwrap(u)}
                        data-testid={`room-an-${u ? "unwrapped" : "wrapped"}`}
                      >
                        {t(u ? "room.an.unwrapped" : "room.an.wrapped")}
                      </button>
                    ))}
                  </div>
                )}
                {phaseView && (
                  <label className="flex items-center gap-1.5">
                    <span className="text-ink-muted">{t("room.an.window")}</span>
                    <select
                      className="aq-select"
                      value={windowMs}
                      onChange={(e) => setWindowMs(Number(e.target.value))}
                      data-testid="room-an-window"
                    >
                      {PHASE_WINDOWS_MS.map((ms) => (
                        <option key={ms} value={ms}>
                          {ms === 0 ? t("room.an.window.full") : t("room.an.window.ms", { ms })}
                        </option>
                      ))}
                    </select>
                  </label>
                )}
                {kind === "fdw" && (
                  <label className="flex items-center gap-1.5">
                    <span className="text-ink-muted">{t("room.an.cycles")}</span>
                    <select
                      className="aq-select"
                      value={cycles}
                      onChange={(e) => setCycles(Number(e.target.value))}
                      data-testid="room-an-cycles"
                    >
                      {FDW_CYCLES.map((n) => (
                        <option key={n} value={n}>
                          {n}
                        </option>
                      ))}
                    </select>
                  </label>
                )}
                <button
                  type="button"
                  className="aq-btn h-[26px] text-[11px]"
                  disabled={pending || requests.length === 0}
                  aria-busy={pending}
                  onClick={runAll}
                  data-testid="btn-room-an-run"
                >
                  {pending ? (
                    <Loader2 size={12} className="animate-spin" aria-hidden="true" />
                  ) : (
                    <Play size={12} aria-hidden="true" />
                  )}
                  <span>{pending ? t("room.an.running") : anyResult ? t("room.an.rerun") : t("room.an.run")}</span>
                </button>
              </div>

              <div className="min-h-[18px]" role="status" aria-live="polite" data-testid="room-an-status">
                {requests.length === 0 && <span className="text-ink-muted">{t("room.an.noCurve")}</span>}
                {pending && <span className="text-ink-muted">{t("room.an.runningLong")}</span>}
                {!pending && allOk && (
                  <span className="flex items-center gap-1 text-ink-muted">
                    <CheckCircle2 size={12} className="text-ok shrink-0" aria-hidden="true" />
                    {t("room.an.done")}
                  </span>
                )}
                {requests.length > 0 && entries.every((e) => !e) && (
                  <span className="text-ink-muted">{t("room.an.notYet")}</span>
                )}
              </div>

              {errCode && (
                <div className="flex items-center gap-1.5 text-ink" role="alert" data-testid="room-an-error">
                  <AlertTriangle size={12} className="text-danger shrink-0" aria-hidden="true" />
                  <span>{ERROR_KEY[errCode] ? t(ERROR_KEY[errCode]!) : t("room.an.errGeneric", { code: errCode })}</span>
                </div>
              )}

              {entry && result && result.kind === "acoustics" && kind === "acoustics" && (
                <AcousticsTable entry={entry} t={t} />
              )}
              {result && result.kind === "etc" && kind === "etc" && (
                <>
                  <EtcPlot result={result} label={t("room.an.plot.etc")} />
                  <div className="text-ink-muted" data-testid="room-an-peaks">
                    <span>{t("room.an.peaks")}: </span>
                    {result.peaks.length === 0 ? (
                      <span>{DASH}</span>
                    ) : (
                      <span className="font-mono tabular-nums">
                        {result.peaks
                          .map((p) => `${(Math.round(p.t_ms * 10) / 10).toFixed(1)} ms ${p.db.toFixed(1)} dB`)
                          .join(" · ")}
                      </span>
                    )}
                  </div>
                </>
              )}
              {result && result.kind === "step" && kind === "step" && (
                <StepPlot result={result} label={t("room.an.plot.step")} />
              )}
              {result && result.kind === "csd" && kind === "csd" && (
                <>
                  <CsdPlot result={result} label={t("room.an.plot.csd")} />
                  <div className="text-ink-muted" data-testid="room-an-csd-note">
                    {t("room.an.csdNote", { n: result.db.length, ms: result.window_ms })}
                  </div>
                </>
              )}
              {phaseView && phaseSeries.length > 0 && (
                <>
                  <div className="text-ink-muted">
                    {t(phaseView === "phase" ? "room.an.unit.deg" : "room.an.unit.ms")}
                  </div>
                  <FreqPlot
                    series={phaseSeries}
                    range={phaseRange}
                    ticks={phaseWrapped ? PHASE_TICKS : undefined}
                    wrap={phaseWrapped}
                    label={t(phaseView === "phase" ? "room.an.plot.phase" : "room.an.plot.gd")}
                    testId={phaseView === "phase" ? "room-phase-canvas" : "room-gd-canvas"}
                  />
                  <div className="text-ink-muted flex flex-col gap-0.5" data-testid="room-an-phase-note">
                    <span>{t("room.an.phaseNote")}</span>
                    {windowMs > 0 && (
                      <span>{t("room.an.windowNote", { ms: windowMs, hz: Math.round(1000 / windowMs) })}</span>
                    )}
                    {phaseView === "group_delay" && <span>{t("room.an.gdNote")}</span>}
                  </div>
                </>
              )}
              {fdwResult && (
                <>
                  <div className="text-ink-muted">{t("room.an.unit.db")}</div>
                  <FreqPlot
                    series={[{ id: "fdw-db", f: fdwResult.f, v: fdwResult.db, style: "line" }]}
                    range={robustRange(
                      [fdwResult.db.filter((_, i) => (fdwResult.f[i] ?? 0) >= RANGE_MIN_HZ)],
                      [-30, 10],
                      12
                    )}
                    label={t("room.an.plot.fdwMag")}
                    testId="room-fdw-mag-canvas"
                  />
                  <div className="text-ink-muted">{t("room.an.unit.deg")}</div>
                  <FreqPlot
                    series={[{ id: "fdw-ph", f: fdwResult.f, v: fdwResult.ph, style: "line" }]}
                    range={[-180, 180]}
                    ticks={PHASE_TICKS}
                    wrap
                    label={t("room.an.plot.fdwPhase")}
                    testId="room-fdw-phase-canvas"
                  />
                  <div className="text-ink-muted" data-testid="room-an-fdw-note">
                    {t("room.an.fdwNote", {
                      n: fdwResult.cycles,
                      ms: fdwAt1k !== null ? (Math.round(fdwAt1k * 10) / 10).toFixed(1) : "–",
                    })}
                  </div>
                </>
              )}
            </>
          )}
        </div>
      )}
    </div>
  );
}
