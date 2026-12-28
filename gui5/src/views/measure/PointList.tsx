import { useState } from "react";
import { AlertTriangle, CheckCircle2, Download, FileText, Loader2, Pencil, Save, Trash2, Upload } from "lucide-react";
import { hasArchiveCap } from "@/dsp/measurementArchive";
import { ActionMenu, type ActionMenuEntry } from "@/components/ActionMenu";
import { SeriesSwatch } from "@/components/chart/ChartLegend";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { PromptDialog } from "@/components/PromptDialog";
import { ReasonButton } from "@/components/ReasonButton";
import { ROOM_PHASE_CAP } from "@/dsp/roomAnalysis";
import { measIrKey } from "@/dsp/roomIrExport";
import { useToolsStore, type RoomIrOp } from "@/store/toolsStore";
import { useDspStore } from "@/store/dspStore";
import type { MeasurementIrVariant } from "@/ws/protocol";
import { useMeasureStore } from "@/views/measure/measureStore";
import type { MeasureModel, T } from "@/views/measure/useMeasureModel";

const IR_ERROR_KEY: Record<string, string> = {
  IR_NOT_FOUND: "room.ir.errNotFound",
  IR_STORE_FAILED: "room.ir.errStore",
  IR_BINARY_UNSUPPORTED: "room.ir.errBinary",
  TIMEOUT: "room.ir.errTimeout",
  UNAUTHORIZED: "rw.errUnauthorized",
  NOT_IMPLEMENTED: "rw.notImplemented",
  BUSY: "room.an.errBusy",
  ANALYSIS_FAILED: "room.ir.errMinPhase",
  INVALID_PARAMS: "room.an.errParams",
};

const IR_OPS: ReadonlyArray<{ op: RoomIrOp; icon: typeof Save; key: string }> = [
  { op: "save", icon: Save, key: "room.ir.save" },
  { op: "load", icon: Upload, key: "room.ir.load" },
  { op: "txt", icon: FileText, key: "room.ir.exportTxt" },
  { op: "wav", icon: Download, key: "room.ir.downloadWav" },
];

/**
 * F3 „Mérések” rész: a pontok listája (láthatóság jelölőnégyzettel, szín- és vonalminta, név, SNR), a kijelölt pont
 * a név gombjával, alatta (ha van IR) a feliratos „IR letöltése (WAV)” gombbal (B1); a ritka műveletek (IR mentése, betöltése, exportja, átnevezés, törlés) a ⋯ menüben. A törlés
 * megerősítést kér. A csatornaváltó a több csatornás mérésnél jelenik meg.
 */
export function PointList({ model, t }: { model: MeasureModel; t: T }) {
  const room = useToolsStore((s) => s.room);
  const runOp = useToolsStore((s) => s.runMeasurementIrOp);
  const deletePoint = useToolsStore((s) => s.deleteMeasurementPoint);
  const clearPoints = useToolsStore((s) => s.clearMeasurementPoints);
  // N8: törölni csak a helyi gép és az adminisztrátori jogú telefon tud (a motor ellenőrzi); másnál nincs gomb
  const admin = useDspStore((s) => s.admin);
  const selectPoint = useMeasureStore((s) => s.selectPoint);
  const toggleVisible = useMeasureStore((s) => s.togglePointVisible);
  const renamePoint = useMeasureStore((s) => s.renamePoint);
  const setChannel = useMeasureStore((s) => s.setChannel);
  const [renameId, setRenameId] = useState<number | null>(null);
  const [deleteId, setDeleteId] = useState<number | null>(null);
  const [clearOpen, setClearOpen] = useState(false);
  const [verifyDelete, setVerifyDelete] = useState<{ id: number; no: number } | null>(null);
  const verifyPts = (room.result?.verify_point_count ?? 0) > 0 ? (room.result?.verify_points ?? []) : [];

  const ch = model.channel;
  const hasPhaseCap = model.caps.includes(ROOM_PHASE_CAP);
  const droppedNo =
    room.irDroppedPointId !== null
      ? model.points.findIndex((p) => p.id === room.irDroppedPointId) + 1 || room.irDroppedPointId
      : null;

  const menuFor = (id: number, hasIr: boolean): ActionMenuEntry[] => {
    const no = model.pointNo(id);
    const busy = room.irBusy !== null || !model.connected;
    const irEntries = (variant?: MeasurementIrVariant): ActionMenuEntry[] =>
      IR_OPS.filter((o) => !(variant && o.op === "txt")).map(({ op, icon: Icon, key }) => {
        const suffix = variant ? `-${variant}` : "";
        return {
          id: `${op}${suffix}`,
          label: variant ? `${t(key)} · ${t("meas.minPhaseShort")}` : t(key),
          icon: <Icon size={12} />,
          disabled: busy,
          testId: `btn-room-ir-${op}${suffix}-${id}-${ch}`,
          onSelect: () => runOp(id, ch, op, no, variant),
        };
      });
    const out: ActionMenuEntry[] = [];
    if (hasIr) {
      out.push(...irEntries());
      if (hasPhaseCap) {
        const min = irEntries("min_phase");
        if (min[0]) min[0].separatorBefore = true;
        out.push(...min);
      }
    }
    out.push({
      id: "rename",
      label: t("meas.rename"),
      icon: <Pencil size={12} />,
      separatorBefore: out.length > 0,
      testId: `meas-point-rename-${id}`,
      onSelect: () => setRenameId(id),
    });
    if (admin) out.push({
      id: "delete",
      label: t("meas.delete"),
      icon: <Trash2 size={12} />,
      danger: true,
      disabled: !model.connected,
      testId: `meas-point-delete-${id}`,
      onSelect: () => setDeleteId(id),
    });
    return out;
  };

  return (
    <div className="flex flex-col gap-2" data-testid="meas-points">
      {model.points.length === 0 ? (
        <p className="m-0 text-[12px] text-ink-muted">{t("meas.noPoints")}</p>
      ) : (
        <ul className="m-0 p-0 list-none flex flex-col gap-0.5" aria-label={t("meas.pointsTitle")}>
          {model.points.map((p, idx) => {
            const selected = p.id === model.selectedId;
            const name = model.pointName(p.id);
            const key = measIrKey(p.id, ch);
            const keyMin = measIrKey(p.id, ch, "min_phase");
            const busy = room.irBusy?.startsWith(`${key}:`) || room.irBusy?.startsWith(`${keyMin}:`);
            const errKey = room.irError?.key === key ? key : room.irError?.key === keyMin ? keyMin : null;
            const errSuffix = errKey === keyMin ? "-min_phase" : "";
            const saved = room.irSaved[key] ?? room.irSaved[keyMin];
            return (
              <li
                key={p.id}
                className={`flex flex-col gap-0.5 rounded-sm px-1.5 py-1 ${selected ? "bg-accent/12" : ""}`}
                data-testid={`meas-point-${p.id}`}
                data-selected={selected ? "true" : "false"}
              >
                <div className="flex items-center gap-1.5 min-w-0">
                  <input
                    type="checkbox"
                    checked={model.visibleIds.has(p.id)}
                    onChange={() => toggleVisible(p.id)}
                    aria-label={t("meas.showPoint", { name })}
                    data-testid={`meas-point-visible-${p.id}`}
                  />
                  <SeriesSwatch colorIndex={idx} kind="measured" />
                  <button
                    type="button"
                    className="flex-1 min-w-0 text-start bg-transparent border-0 p-0 text-[12px] text-ink truncate cursor-pointer hover:underline"
                    aria-pressed={selected}
                    onClick={() => selectPoint(p.id)}
                    title={name}
                    data-testid={`meas-point-select-${p.id}`}
                  >
                    {name}
                  </button>
                  <span className="font-mono text-[11px] text-ink-muted tabular-nums shrink-0">
                    SNR {p.snr_db.toFixed(0)} dB
                  </span>
                  <ActionMenu
                    ariaLabel={t("meas.pointMenu", { name })}
                    entries={menuFor(p.id, Boolean(p.has_ir))}
                    testId={`meas-point-menu-${p.id}`}
                    triggerClassName="aq-btn h-6 w-7 p-0 shrink-0"
                    iconSize={16}
                  />
                </div>
                {/* B1 (2026-12-18): a mért IR letöltése feliratos gombbal a kijelölt pontnál; ugyanaz a művelet, mint a ⋯ menüben */}
                {selected && p.has_ir && (
                  <ReasonButton
                    className="aq-btn self-start ms-6 h-7 px-2.5 text-[12px]"
                    reason={!model.connected ? t("mcal.err.not_sent") : room.irBusy !== null ? t("why.busy") : null}
                    onClick={() => runOp(p.id, ch, "wav", model.pointNo(p.id))}
                    data-testid={`meas-point-wav-${p.id}-${ch}`}
                  >
                    <Download size={14} aria-hidden="true" />
                    {t("room.ir.downloadWav")}
                  </ReasonButton>
                )}
                {busy && (
                  <span className="flex items-center gap-1 ps-6 text-[11px] text-ink-muted" role="status">
                    <Loader2 size={11} className="animate-spin" aria-hidden="true" />
                    {t("room.ir.busy")}
                  </span>
                )}
                {!busy && saved && (
                  <span className="flex items-center gap-1 ps-6 text-[11px] text-ink-muted truncate">
                    <CheckCircle2 size={11} className="text-ok shrink-0" aria-hidden="true" />
                    <span className="truncate">{t("room.ir.savedAs", { name: saved })}</span>
                  </span>
                )}
                {errKey && room.irError && (
                  <span
                    className="flex items-start gap-1 ps-6 text-[11px] text-ink"
                    role="alert"
                    data-testid={`room-ir-error${errSuffix}-${p.id}-${ch}`}
                  >
                    <AlertTriangle size={11} className="text-danger shrink-0 mt-0.5" aria-hidden="true" />
                    <span>
                      {IR_ERROR_KEY[room.irError.code]
                        ? t(IR_ERROR_KEY[room.irError.code]!)
                        : t("room.ir.errGeneric", { code: room.irError.code })}
                    </span>
                  </span>
                )}
                {!p.has_ir && <span className="ps-6 text-[11px] text-ink-subtle">{t("meas.noIrShort")}</span>}
              </li>
            );
          })}
        </ul>
      )}

      {model.channels.length > 1 && model.points.length > 0 && (
        <div className="flex items-center gap-2 text-[12px]">
          <span className="text-ink-muted">{t("room.an.channel")}</span>
          <div className="aq-seg" role="group" aria-label={t("room.an.channel")}>
            {model.channels.map((c) => (
              <button
                key={c}
                type="button"
                aria-pressed={c === ch}
                onClick={() => setChannel(c)}
                data-testid={`meas-channel-${c}`}
              >
                {t(`meas.ch.${c}`)}
              </button>
            ))}
          </div>
        </div>
      )}

      {/* U3d: az ellenőrző pontok csoportja (SNR és törlés; IR-művelet itt nincs, P2) */}
      {verifyPts.length > 0 && (
        <div className="flex flex-col gap-0.5 pt-1 border-t border-border" data-testid="meas-verify-points">
          <span className="text-[11px] text-ink-muted px-1.5">
            {typeof room.result?.verify_round === "number"
              ? t("verify.pointsGroup", { round: room.result.verify_round })
              : t("verify.pointsGroupNoRound")}
          </span>
          <ul className="m-0 p-0 list-none flex flex-col gap-0.5" aria-label={t("verify.pointsGroupNoRound")}>
            {verifyPts.map((p, idx) => (
              <li
                key={p.id}
                className="flex items-center gap-1.5 min-w-0 rounded-sm px-1.5 py-1"
                data-testid={`meas-verify-point-${p.id}`}
              >
                <SeriesSwatch colorIndex={0} kind="verified" />
                <span className="flex-1 min-w-0 text-[12px] text-ink truncate">{t("verify.pointName", { n: idx + 1 })}</span>
                <span className="font-mono text-[11px] text-ink-muted tabular-nums shrink-0">
                  SNR {p.snr_db.toFixed(0)} dB
                </span>
                {admin && (
                  <ReasonButton
                    className="aq-btn w-7 p-0 shrink-0"
                    aria-label={t("verify.deletePointNamed", { n: idx + 1 })}
                    title={t("verify.deletePoint")}
                    reason={
                      !model.connected
                        ? t("mcal.err.not_sent")
                        : room.loadedFromFile
                          ? t("why.loadedFromFile")
                          : room.sweepRunning
                            ? t("why.sweepRunning")
                            : null
                    }
                    onClick={() => setVerifyDelete({ id: p.id, no: idx + 1 })}
                    data-testid={`meas-verify-delete-${p.id}`}
                  >
                    <Trash2 size={13} aria-hidden="true" />
                  </ReasonButton>
                )}
              </li>
            ))}
          </ul>
        </div>
      )}

      {droppedNo !== null && (
        <p className="m-0 text-[11px] text-ink-muted" role="status">
          {t("room.ir.droppedNotice", { n: droppedNo })}
        </p>
      )}

      {/* N8: az összes pont végleges törlése; fájlból betöltött mérésnél nincs (az nem a motor mérése) */}
      {admin && model.points.length > 0 && !room.loadedFromFile && (
        <ReasonButton
          className="aq-btn self-start"
          reason={!model.connected ? t("mcal.err.not_sent") : room.sweepRunning ? t("why.sweepRunning") : null}
          onClick={() => setClearOpen(true)}
          data-testid="btn-meas-delete-all"
        >
          <Trash2 size={13} aria-hidden="true" />
          {t("meas.deleteAll")}
        </ReasonButton>
      )}

      <ConfirmDialog
        open={clearOpen}
        onOpenChange={setClearOpen}
        title={t("meas.deleteAllTitle")}
        description={
          hasArchiveCap(model.caps)
            ? t("arch.clearText")
            : (model.points.length === 1 ? t("meas.deleteAllTextOne") : t("meas.deleteAllText", { n: model.points.length })) +
              (verifyPts.length > 0 ? ` ${t("meas.deleteAllVerify")}` : "")
        }
        confirmLabel={t("meas.deleteAll")}
        danger
        onConfirm={clearPoints}
      />
      <PromptDialog
        open={renameId !== null}
        onOpenChange={(o) => !o && setRenameId(null)}
        title={t("meas.renameTitle")}
        description={t("meas.renameHint")}
        initialValue={renameId !== null ? model.pointName(renameId) : ""}
        confirmLabel={t("lib.save")}
        onSubmit={(v) => {
          if (renameId !== null) renamePoint(renameId, v);
        }}
      />
      <ConfirmDialog
        open={deleteId !== null}
        onOpenChange={(o) => !o && setDeleteId(null)}
        title={t("meas.deleteTitle", { name: deleteId !== null ? model.pointName(deleteId) : "" })}
        description={t("meas.deleteText")}
        confirmLabel={t("meas.deleteConfirm")}
        danger
        onConfirm={() => {
          if (deleteId !== null) deletePoint(deleteId);
        }}
      />
      <ConfirmDialog
        open={verifyDelete !== null}
        onOpenChange={(o) => !o && setVerifyDelete(null)}
        title={t("verify.deleteTitle", { n: verifyDelete?.no ?? 0 })}
        description={t("verify.deleteText")}
        confirmLabel={t("meas.deleteConfirm")}
        danger
        onConfirm={() => {
          if (verifyDelete !== null) deletePoint(verifyDelete.id);
        }}
      />
    </div>
  );
}
