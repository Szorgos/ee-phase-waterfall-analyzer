import { useRef, useState } from "react";
import { AlertTriangle, CheckCircle2, Info, Trash2, Upload } from "lucide-react";
import { translate } from "@/i18n";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { ReasonButton } from "@/components/ReasonButton";
import { micDisplayName } from "@/components/dialogs/RemoteMicList";
import { useAppStore } from "@/store/appStore";
import { useMicStore } from "@/store/micStore";
import { useToolsStore } from "@/store/toolsStore";
import { micKeyForInput, missingMicName } from "@/utils/remoteMic";

type T = (key: string, vars?: Record<string, string | number>) => string;

/** A motor `invalid` hibájának részlete (az olvasó hibakódja, pl. `tooFewPoints: 2. sor`) a meglévő kalibrációs szövegekre. */
const DETAIL_KEYS: Record<string, string> = {
  empty: "rw.calErrEmpty",
  tooFewPoints: "rw.calErrFew",
  notIncreasing: "rw.calErrOrder",
  outOfFreqRange: "rw.calErrFreq",
  outOfGainRange: "rw.calErrGain",
  unparsable: "rw.calErrFormat",
};

/** A kalibrációs művelet hibájának szövege. */
export function calErrorText(t: T, code: string, detail?: string): string {
  if (code === "invalid") {
    const head = (detail ?? "").split(":")[0]!.trim();
    const mapped = DETAIL_KEYS[head];
    if (mapped) return t(mapped);
    if (head === "name") return t("mcal.err.invalid_name");
    return detail ? t("mcal.err.invalidDetail", { detail }) : t("mcal.err.invalid");
  }
  const key = `mcal.err.${code}`;
  const text = t(key);
  return text !== key ? text : t("mcal.err.other", { code });
}

/**
 * K2: a kalibráció a motor tárában (caps „mic_cal_store”), mikrofononként külön kötve.
 * Feltöltés (a motor olvassa be), kötés a tárból, átnevezés, törlés (megerősítéssel), ütközési kérdés, és a böngészőben
 * tárolt régi kalibrációk egyszeri átköltöztetése. Öröklés nincs: másik mikrofon kötését nem veszi át.
 */
export function MicCalPanel() {
  const lang = useAppStore((s) => s.lang);
  const t: T = (key, vars) => translate(lang, key, vars);
  const room = useToolsStore((s) => s.room);
  const items = useMicStore((s) => s.items);
  const bindings = useMicStore((s) => s.bindings);
  const names = useMicStore((s) => s.names);
  const loaded = useMicStore((s) => s.loaded);
  const busy = useMicStore((s) => s.busy);
  const error = useMicStore((s) => s.error);
  const notice = useMicStore((s) => s.notice);
  const conflict = useMicStore((s) => s.conflict);
  const migration = useMicStore((s) => s.migration);
  const bindCal = useMicStore((s) => s.bindCal);
  const renameMic = useMicStore((s) => s.renameMic);
  const uploadCal = useMicStore((s) => s.uploadCal);
  const deleteCal = useMicStore((s) => s.deleteCal);
  const resolveConflict = useMicStore((s) => s.resolveConflict);
  const clearError = useMicStore((s) => s.clearError);
  const startMigration = useMicStore((s) => s.startMigration);
  const dismissMigration = useMicStore((s) => s.dismissMigration);

  const fileRef = useRef<HTMLInputElement | null>(null);
  const [confirmDelete, setConfirmDelete] = useState(false);
  const [nameDraft, setNameDraft] = useState<string | null>(null);

  const micId = room.selectedMicId || "default";
  const micKey = micKeyForInput(micId);
  const dev = room.inputs.find((d) => d.id === micId) ?? null;
  // K12: eltűnt mikrofonnál az utoljára látott név, sosem az azonosító
  const fallbackName =
    micId === "default"
      ? t("rw.micDefault")
      : (missingMicName(micId, room.micLastSeen, names, lang) ?? t("rw.micPrevious"));
  const shownName = dev ? micDisplayName(dev, names, lang) : (names[micKey] ?? fallbackName);
  const boundId = bindings[micKey] ?? null;
  const bound = boundId ? (items.find((i) => i.id === boundId) ?? null) : null;
  const boundCount = boundId ? Object.values(bindings).filter((id) => id === boundId).length : 0;
  const customName = names[micKey] ?? "";
  const draft = nameDraft ?? customName;
  const legacy = room.cal;
  /** Amíg a tár nem érkezett meg, vagy egy művelet még fut, egyik gomb sem nyomható. */
  const wait = !loaded ? t("why.calLoading") : busy ? t("why.busy") : null;

  const noticeText = (() => {
    if (!notice) return null;
    if (notice.kind === "deleteChanged") return t("mcal.deleteChanged");
    return t(notice.kind === "dup" ? "mcal.dup" : "mcal.saved", { file: notice.fileName ?? "" });
  })();

  return (
    <div className="rounded-sm border border-border bg-surface-0 p-3 flex flex-col gap-2" data-testid="mcal-panel">
      <div className="flex flex-wrap items-center justify-between gap-2">
        <span className="font-medium text-ink">{t("mcal.title")}</span>
        <span className="text-[11px] text-ink-muted truncate" data-testid="mcal-mic">
          {t("mcal.forMic", { name: shownName })}
        </span>
      </div>

      {/* Átköltöztetés a böngészőből (egyszeri; a helyi másolat csak a sikeres mentés után törlődik) */}
      {(migration.phase === "offer" || migration.phase === "running" || migration.phase === "failed" || migration.phase === "done") &&
        (migration.phase !== "done" || migration.migrated > 0) && (
          <div className="flex flex-col gap-1.5 p-2.5 rounded-sm border border-accent/50 bg-accent/12 text-ink text-[11px]" data-testid="mcal-migration" data-phase={migration.phase}>
            {migration.phase === "offer" && (
              <>
                <span>{t("mcal.mig.offer", { n: migration.items.length })}</span>
                <div className="flex items-center gap-1.5">
                  <button
                    type="button"
                    className="aq-btn aq-btn-primary"
                    disabled={!loaded || busy}
                    onClick={startMigration}
                    data-testid="mcal-mig-start"
                  >
                    {t("mcal.mig.start")}
                  </button>
                  <button type="button" className="aq-btn aq-btn-ghost" onClick={dismissMigration} data-testid="mcal-mig-later">
                    {t("mcal.mig.later")}
                  </button>
                </div>
              </>
            )}
            {migration.phase === "running" && (
              <span role="status">{t("mcal.mig.running", { done: migration.migrated + migration.failed, n: migration.items.length })}</span>
            )}
            {migration.phase === "done" && <span role="status">{t("mcal.mig.done", { n: migration.migrated })}</span>}
            {migration.phase === "failed" && (
              <span role="alert">{t("mcal.mig.failed", { failed: migration.failed, done: migration.migrated })}</span>
            )}
          </div>
        )}

      {/* A kötött kalibráció */}
      <div className="flex flex-col gap-0.5" data-testid="mcal-current">
        {bound ? (
          <>
            <span className="text-ink font-medium break-words">
              {bound.angle === 0 || bound.angle === 90
                ? t("mcal.currentAngle", { file: bound.file_name, angle: bound.angle })
                : t("mcal.current", { file: bound.file_name })}
            </span>
            <span className="text-[11px] text-ink-muted tabular-nums">
              {t("mcal.points", { n: bound.points_n, min: Math.round(bound.min_hz), max: Math.round(bound.max_hz) })}
            </span>
            {bound.serial && (
              <span className="text-[11px] text-ink-muted" data-testid="mcal-serial">
                {t("mcal.serial", { serial: bound.serial })}
              </span>
            )}
          </>
        ) : legacy ? (
          <span className="text-ink" data-testid="mcal-legacy">
            {t("mcal.legacyLocal", { file: legacy.fileName })}
          </span>
        ) : (
          <span className="text-ink-muted">{t("mcal.none")}</span>
        )}
      </div>

      {/* Választás a tárból (egy koppintás) + feltöltés + törlés */}
      <div className="flex flex-wrap items-center gap-2">
        <select
          className="aq-select min-w-[200px] flex-1"
          aria-label={t("mcal.pick")}
          value={boundId ?? ""}
          disabled={!loaded || busy}
          onChange={(e) => bindCal(micKey, e.target.value || null)}
          data-testid="mcal-select"
        >
          <option value="">{t("mcal.pickNone")}</option>
          {items.map((it) => (
            <option key={it.id} value={it.id}>
              {it.angle === 0 || it.angle === 90 ? `${it.file_name} (${it.angle}°)` : it.file_name}
            </option>
          ))}
        </select>
        <input
          ref={fileRef}
          type="file"
          accept=".cal,.txt,.frd,.csv"
          className="hidden"
          data-testid="mcal-file"
          onChange={(e) => {
            const f = e.target.files?.[0] ?? null;
            e.target.value = "";
            if (f) void uploadCal(micKey, f);
          }}
        />
        <button
          type="button"
          className="aq-btn"
          disabled={!loaded || busy}
          onClick={() => fileRef.current?.click()}
          data-testid="mcal-upload"
        >
          <Upload size={12} aria-hidden="true" />
          <span>{t("mcal.upload")}</span>
        </button>
        <ReasonButton
          className="aq-btn aq-btn-ghost"
          reason={wait ?? (bound ? null : t("mcal.none"))}
          onClick={() => setConfirmDelete(true)}
          data-testid="mcal-delete"
        >
          <Trash2 size={12} aria-hidden="true" />
          <span>{t("mcal.delete")}</span>
        </ReasonButton>
      </div>
      <span className="text-[11px] text-ink-muted">{t("mcal.uploadHint")}</span>

      {/* Ütközés: a gépen közben mást állítottak be */}
      {conflict && (
        <div className="flex flex-col gap-1.5 p-2.5 rounded-sm border border-warn/60 bg-warn/15 text-ink text-[11px]" role="alertdialog" aria-label={t("mcal.conflict.title")} data-testid="mcal-conflict">
          <strong>{t("mcal.conflict.title")}</strong>
          <span>
            {conflict.op.kind === "rename"
              ? t("mcal.conflict.rename", { theirs: conflict.theirs ?? t("mcal.conflict.nothing") })
              : t("mcal.conflict.bind", { theirs: conflict.theirs ?? t("mcal.conflict.nothing") })}
          </span>
          <div className="flex flex-wrap items-center gap-1.5">
            <button type="button" className="aq-btn" onClick={() => resolveConflict(false)} data-testid="mcal-keep-theirs">
              {t("mcal.conflict.keepTheirs", { theirs: conflict.theirs ?? t("mcal.conflict.nothing") })}
            </button>
            <button type="button" className="aq-btn aq-btn-primary" onClick={() => resolveConflict(true)} data-testid="mcal-keep-mine">
              {t("mcal.conflict.keepMine", { mine: conflict.mine ?? t("mcal.conflict.nothing") })}
            </button>
          </div>
        </div>
      )}

      {/* A mikrofon neve (a gépen tárolódik) */}
      <div className="flex flex-wrap items-center gap-2 pt-1.5 border-t border-border">
        <label className="flex items-center gap-1.5 text-[11px] text-ink-muted flex-1 min-w-[200px]">
          <span className="shrink-0">{t("mcal.rename")}</span>
          <input
            type="text"
            className="aq-text-input flex-1"
            maxLength={60}
            value={draft}
            disabled={!loaded || busy}
            onChange={(e) => setNameDraft(e.target.value)}
            data-testid="mcal-name"
          />
        </label>
        <ReasonButton
          className="aq-btn"
          reason={wait ?? (draft.trim() === "" ? t("why.nameEmpty") : draft.trim() === customName ? t("why.nameSame") : null)}
          onClick={() => {
            if (renameMic(micKey, draft.trim())) setNameDraft(null);
          }}
          data-testid="mcal-name-save"
        >
          {t("mcal.renameSave")}
        </ReasonButton>
        {customName && (
          <button
            type="button"
            className="aq-btn aq-btn-ghost"
            disabled={!loaded || busy}
            onClick={() => {
              if (renameMic(micKey, null)) setNameDraft(null);
            }}
            data-testid="mcal-name-reset"
          >
            {t("mcal.renameReset")}
          </button>
        )}
      </div>

      {noticeText && (
        <div className="flex items-start gap-2 text-[11px] text-ink" role="status" data-testid="mcal-notice">
          <CheckCircle2 size={13} className="text-ok shrink-0 mt-0.5" aria-hidden="true" />
          <span>
            {noticeText}
            {notice?.serialMismatch && notice.serial ? ` ${t("mcal.serialMismatch", { serial: notice.serial })}` : ""}
          </span>
        </div>
      )}
      {error && (
        <div className="flex items-start gap-2 p-2 rounded-sm border border-danger/60 bg-danger/15 text-ink text-[11px]" role="alert" data-testid="mcal-error">
          <AlertTriangle size={13} className="text-danger shrink-0 mt-0.5" aria-hidden="true" />
          <span className="flex-1">{calErrorText(t, error.code, error.detail)}</span>
          <button type="button" className="aq-btn aq-btn-ghost" onClick={clearError}>
            {t("common.close")}
          </button>
        </div>
      )}

      <div className="flex items-start gap-1.5 text-[11px] text-ink-muted">
        <Info size={12} className="shrink-0 mt-0.5" aria-hidden="true" />
        <span>
          {t("mcal.sync")} {t("mcal.renameHint")}
        </span>
      </div>

      <ConfirmDialog
        open={confirmDelete && bound !== null}
        onOpenChange={setConfirmDelete}
        title={t("mcal.deleteTitle")}
        description={`${t("mcal.deleteText", { file: bound?.file_name ?? "" })}${boundCount > 0 ? ` ${t("mcal.deleteBound", { n: boundCount })}` : ""}`}
        confirmLabel={t("mcal.deleteConfirm")}
        onConfirm={() => {
          if (bound) deleteCal(bound.id);
        }}
      />
    </div>
  );
}
