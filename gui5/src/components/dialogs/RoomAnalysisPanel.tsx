import { useState } from "react";
import { AlertTriangle, CheckCircle2, ChevronDown, ChevronRight, Loader2, Play } from "lucide-react";
import { translate } from "@/i18n";
import {
  analysisChannels,
  analysisKey,
  bandLabel,
  decayText,
  fixedOrNull,
  ROOM_ANALYSIS_CAP,
  type RoomAnalysisEntry,
} from "@/dsp/roomAnalysis";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import type { AnalysisBand, AnalysisBands, AnalysisKind, MeasurementIrChannel } from "@/ws/protocol";
import { CsdPlot, EtcPlot, StepPlot } from "@/components/dialogs/RoomAnalysisPlots";

const KINDS: AnalysisKind[] = ["acoustics", "etc", "step", "csd"];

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
  const room = useToolsStore((s) => s.room);
  const request = useToolsStore((s) => s.requestRoomAnalysis);
  const [open, setOpen] = useState(true);
  const [pickPoint, setPickPoint] = useState<number | null>(null);
  const [pickChannel, setPickChannel] = useState<MeasurementIrChannel | null>(null);
  const [kind, setKind] = useState<AnalysisKind>("acoustics");
  const [bands, setBands] = useState<AnalysisBands>("octave");
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const withIr = room.points.map((p, idx) => ({ p, no: idx + 1 })).filter((x) => x.p.has_ir);
  const channels = analysisChannels(room.result?.channel);
  const sel = withIr.find((x) => x.p.id === pickPoint) ?? withIr[0];
  const channel = pickChannel && channels.includes(pickChannel) ? pickChannel : channels[0]!;
  const key = sel ? analysisKey(sel.p.id, channel, kind, bands) : "";
  const entry: RoomAnalysisEntry | undefined = key ? room.analysis[key] : undefined;
  const pending = entry?.status === "pending";

  // Mi akadályozza a kérést? (a felirat a tényleges okot mondja)
  const blocked = !hasCap ? "room.an.noCap" : !connected ? "room.an.offline" : !sel ? "room.an.noIr" : null;

  const result = entry?.result ?? null;
  const errCode = entry?.status === "error" ? entry.error : null;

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
                {KINDS.map((k) => (
                  <button
                    key={k}
                    type="button"
                    role="tab"
                    aria-selected={kind === k}
                    className={`aq-btn h-[28px] text-[11px] ${kind === k ? "aq-btn-primary" : ""}`}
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
                <button
                  type="button"
                  className="aq-btn h-[26px] text-[11px]"
                  disabled={pending}
                  aria-busy={pending}
                  onClick={() => request(sel.p.id, channel, kind, bands)}
                  data-testid="btn-room-an-run"
                >
                  {pending ? (
                    <Loader2 size={12} className="animate-spin" aria-hidden="true" />
                  ) : (
                    <Play size={12} aria-hidden="true" />
                  )}
                  <span>{pending ? t("room.an.running") : result ? t("room.an.rerun") : t("room.an.run")}</span>
                </button>
              </div>

              <div className="min-h-[18px]" role="status" aria-live="polite" data-testid="room-an-status">
                {pending && <span className="text-ink-muted">{t("room.an.runningLong")}</span>}
                {entry?.status === "ok" && (
                  <span className="flex items-center gap-1 text-ink-muted">
                    <CheckCircle2 size={12} className="text-ok shrink-0" aria-hidden="true" />
                    {t("room.an.done")}
                  </span>
                )}
                {!entry && <span className="text-ink-muted">{t("room.an.notYet")}</span>}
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
            </>
          )}
        </div>
      )}
    </div>
  );
}
