/**
 * A Mérés nézet „Mérések” oldala: a megőrzött mérések listája, és két kijelölt mérés összevetése.
 * Elfogadott terv: `_eszkozok/merestar-rajz-2026-12-26/merestar-rajz.png`.
 */
import { useEffect, useMemo, useRef, useState } from "react";
import { AlertTriangle, ArrowLeftRight, Download, FolderOpen, Loader2, Pencil, Save, Search, Trash2 } from "lucide-react";
import { MeasureChart, type ChartWheelZoom } from "@/components/chart/MeasureChart";
import type { ChartSeries, YAxisSpec } from "@/components/chart/chartModel";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { Card } from "@/components/ui/Card";
import { compareMeasurements, curveText, itemTime, matches, megabytes, type ArchiveCurve, type ArchiveItem } from "@/dsp/measurementArchive";
import { triggerTextDownload } from "@/dsp/presets";
import { dateTimeText } from "@/dsp/storedMeasurement";
import { useAppStore } from "@/store/appStore";
import { useArchiveStore } from "@/store/archiveStore";
import { useDspStore } from "@/store/dspStore";
import { useSystemStore } from "@/store/systemStore";
import { useToolsStore } from "@/store/toolsStore";
import { CHANNEL_TOKENS } from "@/theme/chartSeries";
import { loadMeasurementFile } from "@/views/measure/loadMeasurementFile";
import type { T } from "@/views/measure/useMeasureModel";

const ERROR_KEY: Record<string, string> = {
  UNAUTHORIZED: "arch.err.rights",
  BUSY: "arch.err.busy",
  ARCHIVE_FULL: "arch.err.full",
  LOW_SPACE: "arch.err.space",
  BROKEN: "arch.err.broken",
  NEWER_VERSION: "arch.err.newer",
  NOT_FOUND: "arch.err.gone",
  NO_POINTS: "arch.err.empty",
  NOT_SENT: "room.an.offline",
};
const CHANNEL_KEY: Record<string, string> = { both: "arch.ch.both", left: "meas.ch.left", right: "meas.ch.right", mono: "arch.ch.mono" };

/** A lista kis görbéje: 20 Hz – 20 kHz, a saját átlaga körül ±15 dB. */
function Sparkline({ curve, mark }: { curve: ArchiveCurve | null | undefined; mark: "a" | "b" | null }) {
  const d = useMemo(() => {
    if (!curve) return "";
    const step = Math.max(1, Math.floor(curve.freq.length / 90));
    const pts = curve.freq.map((f, i) => [f, curve.avg_db[i]!] as const).filter(([f, v], i) => i % step === 0 && f >= 20 && f <= 20000 && Number.isFinite(v));
    const mid = pts.reduce((s, p) => s + p[1], 0) / Math.max(1, pts.length);
    return pts.map(([f, v], i) => `${i ? "L" : "M"}${(3 + (98 * Math.log(f / 20)) / Math.log(1000)).toFixed(1)} ${(26 - 1.5 * Math.max(-15, Math.min(15, v - mid))).toFixed(1)}`).join("");
  }, [curve]);
  return (
    <svg viewBox="0 0 104 52" className="aq-arch-mini" data-mark={mark ?? undefined} aria-hidden="true">
      {d && <path d={d} />}
    </svg>
  );
}

export function ArchivePage({ t, wheelZoom = "plain" }: { t: T; wheelZoom?: ChartWheelZoom }) {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const admin = useDspStore((s) => s.admin);
  const { loaded, items, totalBytes, currentId, curves, a, b, query, opening, error } = useArchiveStore();
  const st = useArchiveStore.getState();
  const result = useToolsStore((s) => s.room.result);
  const [renaming, setRenaming] = useState<{ id: string; name: string } | null>(null);
  const [deleting, setDeleting] = useState<ArchiveItem | null>(null);
  const [saveName, setSaveName] = useState<string | null>(null);
  const [cursor, setCursor] = useState<number | null>(null);
  const box = useRef<HTMLInputElement | null>(null);
  const picker = useRef<HTMLInputElement | null>(null);
  useEffect(() => useArchiveStore.getState().requestList(), [connected]);
  useEffect(() => box.current?.select(), [renaming?.id, saveName !== null]);

  const when = (i: ArchiveItem) => (itemTime(i) > 0 ? dateTimeText(itemTime(i) * 1000, lang) : t("meas.stored.timeUnknown"));
  const title = (i: ArchiveItem) => i.name || t("arch.unnamed");
  const shown = items.filter((i) => matches(`${title(i)} ${when(i)}`, query));
  const [ia, ib] = [items.find((i) => i.id === a), items.find((i) => i.id === b)];
  const [ca, cb] = [a ? curves[a] : null, b ? curves[b] : null];

  const target = useMemo(() => (result?.target_dbs?.length === result?.freqs?.length && result ? { freqs: result.freqs, dbs: result.target_dbs } : null), [result]);
  const diff = useMemo(() => (ca && cb ? compareMeasurements(ca, cb, target) : null), [ca, cb, target]);
  const nameA = ia ? title(ia) : "";
  const nameB = ib ? title(ib) : "";
  const series = useMemo<ChartSeries[]>(
    () => [
      ...(ca ? [{ id: "a", label: `A: ${nameA}`, colorIndex: 0, paint: { token: CHANNEL_TOKENS.left }, kind: "measured" as const, x: ca.freq, y: ca.avg_db }] : []),
      ...(cb ? [{ id: "b", label: `B: ${nameB}`, colorIndex: 1, paint: { token: CHANNEL_TOKENS.right }, kind: "measured" as const, x: cb.freq, y: cb.avg_db }] : []),
    ],
    [ca, cb, nameA, nameB]
  );
  const diffSeries = useMemo<ChartSeries[]>(() => (diff ? [{ id: "diff", label: t("arch.diff"), colorIndex: 2, paint: { token: CHANNEL_TOKENS.target }, kind: "measured", x: diff.freq, y: diff.db }] : []), [diff, t]);
  const xAxis = useMemo(() => ({ kind: "logFreq" as const, title: t("chart.axis.freq"), domain: [20, 20000] as [number, number] }), [t]);
  const yAxis = useMemo<YAxisSpec>(() => ({ title: t("chart.axis.level"), unit: "dB", range: [-25, 15], decimals: 1, signed: true }), [t]);
  const reach = Math.max(6, Math.ceil(Math.max(0, ...(diff?.db.map((v) => (Number.isFinite(v) ? Math.abs(v) : 0)) ?? [])) / 3) * 3);
  const dAxis = useMemo<YAxisSpec>(() => ({ title: t("chart.axis.level"), unit: "dB", range: [-reach, reach], decimals: 1, signed: true }), [reach, t]);
  const n = (v: number, d: number, signed = false) => v.toLocaleString(lang, { minimumFractionDigits: d, maximumFractionDigits: d, signDisplay: signed ? "exceptZero" : "auto" });

  const canSave = result !== null && (result.points?.length ?? 0) > 0 && currentId === null;
  const save = () => {
    st.saveCurrent(saveName ?? "");
    setSaveName(null);
  };

  const fromFile = async (file: File | undefined) => {
    if (file && !(await loadMeasurementFile(file))) useSystemStore.getState().showToast(t("rw.invalidSession"), "error");
  };

  return (
    <div className="aq-arch" data-testid="archive-page">
      <Card aria-label={t("meas.page.archive")} className="aq-arch-list">
        <div className="aq-shape-head">
          <h2>{t("meas.page.archive")}</h2>
          {canSave && saveName === null && (
            <button type="button" className="aq-btn ms-auto" disabled={!connected} onClick={() => setSaveName("")} data-testid="arch-save">
              <Save size={13} aria-hidden="true" /> {t("arch.saveCurrent")}
            </button>
          )}
        </div>
        {saveName !== null && (
          <form
            className="aq-arch-name"
            onSubmit={(e) => {
              e.preventDefault();
              save();
            }}
          >
            <input ref={box} className="aq-input" value={saveName} maxLength={80} placeholder={t("arch.namePlaceholder")} aria-label={t("arch.name")} onChange={(e) => setSaveName(e.target.value)} onKeyDown={(e) => e.key === "Escape" && setSaveName(null)} data-testid="arch-save-name" />
            <button type="submit" className="aq-btn aq-btn-primary" data-testid="arch-save-ok">
              {t("arch.ok")}
            </button>
          </form>
        )}
        <p className="aq-shape-note">{t("arch.intro")}</p>
        <div className="aq-arch-tools">
          <label className="aq-arch-search">
            <Search size={14} aria-hidden="true" />
            <input type="search" value={query} placeholder={t("arch.search")} aria-label={t("arch.search")} onChange={(e) => st.setQuery(e.target.value)} data-testid="arch-search" />
          </label>
          <button type="button" className="aq-btn" onClick={() => picker.current?.click()} data-testid="arch-file">
            {t("arch.fromFile")}
          </button>
          <input
            ref={picker}
            type="file"
            accept=".json,application/json"
            hidden
            onChange={(e) => {
              void fromFile(e.target.files?.[0]);
              e.target.value = "";
            }}
            data-testid="arch-file-input"
          />
        </div>
        {error && (
          <p className="aq-arch-error" role="alert" data-testid="arch-error">
            <AlertTriangle size={14} aria-hidden="true" /> {t(ERROR_KEY[error.code] ?? "arch.err.failed")}
          </p>
        )}
        <div className="aq-arch-items" role="list">
          {!loaded && connected && (
            <p className="aq-shape-note" role="status">
              <Loader2 size={13} className="animate-spin inline" aria-hidden="true" /> {t("arch.loading")}
            </p>
          )}
          {loaded && items.length === 0 && <p className="aq-shape-note" data-testid="arch-empty">{t("arch.empty")}</p>}
          {loaded && items.length > 0 && shown.length === 0 && <p className="aq-shape-note">{t("arch.noHit")}</p>}
          {shown.map((i) => {
            const mark = i.id === a ? "a" : i.id === b ? "b" : null;
            const edit = renaming?.id === i.id;
            return (
              <div key={i.id} role="listitem" className="aq-arch-item" data-mark={mark ?? undefined} data-testid={`arch-item-${i.id}`}>
                <button type="button" className="aq-arch-pick" aria-pressed={mark !== null} disabled={i.broken} onClick={() => st.toggle(i.id)} data-testid={`arch-pick-${i.id}`}>
                  <span className="aq-arch-title">
                    {mark && <i className="aq-arch-mark" data-mark={mark}>{mark.toUpperCase()}</i>}
                    <b data-plain={!i.name || undefined}>{title(i)}</b>
                    {i.id === currentId && <em>{t("arch.opened")}</em>}
                  </span>
                  <span>{when(i)}</span>
                  <span>{i.broken ? t("arch.err.broken") : [t("arch.points", { n: i.points }), i.channels && CHANNEL_KEY[i.channels] ? t(CHANNEL_KEY[i.channels]!) : null, i.cal ? t("arch.cal") : null].filter(Boolean).join(" · ")}</span>
                  <Sparkline curve={curves[i.id]} mark={mark} />
                </button>
                {edit && (
                  <form
                    className="aq-arch-name"
                    onSubmit={(e) => {
                      e.preventDefault();
                      st.rename(i.id, renaming.name);
                      setRenaming(null);
                    }}
                  >
                    <input ref={box} className="aq-input" value={renaming.name} maxLength={80} placeholder={t("arch.namePlaceholder")} aria-label={t("arch.name")} onChange={(e) => setRenaming({ id: i.id, name: e.target.value })} onKeyDown={(e) => e.key === "Escape" && setRenaming(null)} data-testid={`arch-name-${i.id}`} />
                    <button type="submit" className="aq-btn aq-btn-primary" data-testid={`arch-name-ok-${i.id}`}>
                      {t("arch.ok")}
                    </button>
                  </form>
                )}
                {(mark || i.broken) && !edit && (
                  <div className="aq-arch-actions">
                    {!i.broken && i.id !== currentId && (
                      <button type="button" className="aq-btn" disabled={!connected || opening !== null} onClick={() => st.open(i.id)} data-testid={`arch-open-${i.id}`}>
                        {opening === i.id ? <Loader2 size={13} className="animate-spin" aria-hidden="true" /> : <FolderOpen size={13} aria-hidden="true" />} {t("arch.open")}
                      </button>
                    )}
                    {admin && !i.broken && (
                      <button type="button" className="aq-btn" disabled={!connected} onClick={() => setRenaming({ id: i.id, name: i.name })} data-testid={`arch-rename-${i.id}`}>
                        <Pencil size={13} aria-hidden="true" /> {t("meas.rename")}
                      </button>
                    )}
                    {curves[i.id] && (
                      <button type="button" className="aq-btn" onClick={() => triggerTextDownload("aqulify_measurement.txt", curveText(`${title(i)} · ${when(i)}`, curves[i.id]!))} data-testid={`arch-export-${i.id}`}>
                        <Download size={13} aria-hidden="true" /> {t("arch.export")}
                      </button>
                    )}
                    {admin && (
                      <button type="button" className="aq-btn" disabled={!connected} onClick={() => setDeleting(i)} data-testid={`arch-delete-${i.id}`}>
                        <Trash2 size={13} aria-hidden="true" /> {t("meas.delete")}
                      </button>
                    )}
                  </div>
                )}
              </div>
            );
          })}
        </div>
        {loaded && items.length > 0 && <p className="aq-shape-note" data-testid="arch-total">{t("arch.total", { n: items.length, mb: n(megabytes(totalBytes), megabytes(totalBytes) < 10 ? 1 : 0) })}</p>}
      </Card>

      <div className="aq-arch-right">
        <Card aria-label={t("arch.compare")} className="aq-arch-chart">
          <h2>{t("arch.compare")}</h2>
          <div className="aq-arch-pair">
            {([["a", ia], ["b", ib]] as const).map(([m, i]) => (
              <div key={m} data-testid={`arch-side-${m}`}>
                <i className="aq-arch-mark" data-mark={m}>{m.toUpperCase()}</i>
                <span>
                  {i ? title(i) : t("arch.pick")}
                  {i && <small>{when(i)}</small>}
                </span>
              </div>
            ))}
            <button type="button" className="aq-btn" disabled={!a || !b} onClick={st.swap} data-testid="arch-swap">
              <ArrowLeftRight size={13} aria-hidden="true" /> {t("arch.swap")}
            </button>
          </div>
          <MeasureChart testId="arch-chart" label={t("arch.compare")} xAxis={xAxis} yAxis={yAxis} series={series} state={{ kind: series.length > 0 ? "ready" : (a && !(a in curves)) || (b && !(b in curves)) ? "loading" : "ready" }} wheelZoom={wheelZoom} exportName="aqulify_measurements" imageTitle={t("arch.compare")} cursor={cursor} onCursorChange={setCursor} heightClass="flex-1 min-h-[220px]" className="flex-1 min-h-0" />
        </Card>
        {diff && (
          <Card aria-label={t("arch.diff")} className="aq-arch-diff">
            <h2>
              {t("arch.diff")} <small>{t("arch.diffHint")}</small>
            </h2>
            <MeasureChart testId="arch-diff-chart" label={t("arch.diff")} xAxis={xAxis} yAxis={dAxis} series={diffSeries} state={{ kind: "ready" }} wheelZoom={wheelZoom} exportName="aqulify_difference" imageTitle={t("arch.diff")} cursor={cursor} onCursorChange={setCursor} legend={false} heightClass="h-[130px]" />
            <div className="aq-arch-facts">
              {diff.biggest && (
                <div data-testid="arch-fact-change">
                  <b>{n(diff.biggest.db, 1, true)} dB</b>
                  <span>{t("arch.fact.change", { hz: n(Math.round(diff.biggest.hz), 0) })}</span>
                </div>
              )}
              {diff.target && (
                <div data-testid="arch-fact-target">
                  <b>
                    {n(diff.target.a, 1)} → {n(diff.target.b, 1)} dB
                  </b>
                  <span>{t("arch.fact.target")}</span>
                </div>
              )}
              {diff.decay && (
                <div data-testid="arch-fact-decay">
                  <b>
                    {n(diff.decay.a, 2)} → {n(diff.decay.b, 2)} s
                  </b>
                  <span>{t("arch.fact.decay")}</span>
                </div>
              )}
            </div>
          </Card>
        )}
      </div>

      <ConfirmDialog
        open={deleting !== null}
        onOpenChange={(o) => !o && setDeleting(null)}
        title={t("arch.deleteTitle")}
        description={deleting ? t("arch.deleteText", { name: `${title(deleting)} (${when(deleting)})` }) : ""}
        confirmLabel={t("arch.deleteConfirm")}
        danger
        onConfirm={() => {
          if (deleting) st.remove(deleting.id);
          setDeleting(null);
        }}
      />
    </div>
  );
}
