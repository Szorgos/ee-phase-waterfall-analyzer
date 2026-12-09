import { useState } from "react";
import { AlertTriangle, CheckCircle2, ChevronDown, ChevronRight, Download, FileText, Save, Upload } from "lucide-react";
import { translate } from "@/i18n";
import { ROOM_PHASE_CAP } from "@/dsp/roomAnalysis";
import { measIrKey } from "@/dsp/roomIrExport";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore, type RoomIrOp } from "@/store/toolsStore";
import type { MeasurementIrChannel, MeasurementIrVariant } from "@/ws/protocol";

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

/** A mérés csatornája szerint a pontonként megtartott IR-ek csatornái. */
function irChannels(channel: string | undefined): MeasurementIrChannel[] {
  if (channel === "left") return ["left"];
  if (channel === "right") return ["right"];
  return ["left", "right"];
}

/** Egy IR-változat (mért vagy minimálfázisú) műveletgombjai és hibája. */
function IrOpRow({
  pointId,
  no,
  ch,
  variant,
  ops,
  t,
}: {
  pointId: number;
  no: number;
  ch: MeasurementIrChannel;
  variant?: MeasurementIrVariant;
  ops: { op: RoomIrOp; icon: typeof Save; key: string }[];
  t: (key: string, vars?: Record<string, string | number>) => string;
}) {
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const room = useToolsStore((s) => s.room);
  const runOp = useToolsStore((s) => s.runMeasurementIrOp);
  const key = measIrKey(pointId, ch, variant);
  const busyOp = room.irBusy?.startsWith(`${key}:`) ? room.irBusy.slice(key.length + 1) : null;
  const err = room.irError?.key === key ? room.irError.code : null;
  const suffix = variant ? `-${variant}` : "";
  return (
    <>
      <div className="flex flex-wrap gap-1.5">
        {ops.map(({ op, icon: Icon, key: labelKey }) => (
          <button
            key={op}
            type="button"
            className="aq-btn h-[26px] text-[11px]"
            disabled={!connected || room.irBusy !== null}
            aria-busy={busyOp === op}
            onClick={() => runOp(pointId, ch, op, no, variant)}
            data-testid={`btn-room-ir-${op}${suffix}-${pointId}-${ch}`}
          >
            <Icon size={12} aria-hidden="true" />
            <span>{busyOp === op ? t(variant ? "room.ir.busyMin" : "room.ir.busy") : t(labelKey)}</span>
          </button>
        ))}
      </div>
      {err && (
        <div className="flex items-center gap-1.5 text-ink" role="alert" data-testid={`room-ir-error${suffix}-${pointId}-${ch}`}>
          <AlertTriangle size={12} className="text-danger shrink-0" aria-hidden="true" />
          <span>{IR_ERROR_KEY[err] ? t(IR_ERROR_KEY[err]) : t("room.ir.errGeneric", { code: err })}</span>
        </div>
      )}
    </>
  );
}

/**
 * R0: a szobamérés megtartott impulzusválaszai a 4. lépésben, pontonként és csatornánként:
 * mentés a konvolver IR-tárába (profilként), betöltés a konvolverbe, frekvenciamenet-export (`Hz dB fázis`),
 * IR letöltése WAV-ként. A motor legfeljebb 10 pont IR-jét őrzi; a kiesést jelezzük.
 * R3a (caps „room_phase”): ugyanezek a minimálfázisú változatra (a motor a mért amplitúdóból állítja elő).
 */
export function RoomIrPanel() {
  const lang = useAppStore((s) => s.lang);
  const room = useToolsStore((s) => s.room);
  const hasPhaseCap = useDspStore((s) => s.caps.includes(ROOM_PHASE_CAP));
  const [open, setOpen] = useState(true);
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  const channels = irChannels(room.result?.channel);
  const withIr = room.points.map((p, idx) => ({ p, no: idx + 1 })).filter((x) => x.p.has_ir);
  const droppedNo =
    room.irDroppedPointId !== null
      ? room.points.findIndex((p) => p.id === room.irDroppedPointId) + 1 || room.irDroppedPointId
      : null;

  const ops: { op: RoomIrOp; icon: typeof Save; key: string }[] = [
    { op: "save", icon: Save, key: "room.ir.save" },
    { op: "load", icon: Upload, key: "room.ir.load" },
    { op: "txt", icon: FileText, key: "room.ir.exportTxt" },
    { op: "wav", icon: Download, key: "room.ir.downloadWav" },
  ];
  // A minimálfázisú változatnak nincs szövegexportja
  const minOps = ops.filter((o) => o.op !== "txt");

  return (
    <div className="rounded-sm border border-border bg-surface-0" data-testid="room-ir-panel">
      <button
        type="button"
        className="aq-btn aq-btn-ghost w-full justify-start h-[28px] px-2.5 text-[11px]"
        onClick={() => setOpen((v) => !v)}
        aria-expanded={open}
        data-testid="btn-room-ir-toggle"
      >
        {open ? <ChevronDown size={13} aria-hidden="true" /> : <ChevronRight size={13} aria-hidden="true" />}
        <span>{t("room.ir.title")}</span>
      </button>

      {open && (
        <div className="flex flex-col gap-2 px-2.5 pb-2.5 text-[11px]">
          <div className="text-ink-muted">{t("room.ir.hint")}</div>

          {droppedNo !== null && (
            <div className="px-2.5 py-1.5 rounded-sm border border-border bg-surface-1 text-ink-muted" role="status">
              {t("room.ir.droppedNotice", { n: droppedNo })}
            </div>
          )}

          {withIr.length === 0 ? (
            <div className="text-ink-muted">{t("room.ir.none")}</div>
          ) : (
            withIr.map(({ p, no }) =>
              channels.map((ch) => {
                const key = measIrKey(p.id, ch);
                const savedAs = room.irSaved[key];
                const savedMin = room.irSaved[measIrKey(p.id, ch, "min_phase")];
                return (
                  <div
                    key={key}
                    className="flex flex-col gap-1 border-t border-border pt-2 first:border-t-0 first:pt-0"
                    data-testid={`room-ir-row-${p.id}-${ch}`}
                  >
                    <div className="flex flex-wrap items-center gap-x-3 gap-y-1">
                      <span className="font-mono tabular-nums text-ink">
                        #{no} · {t(`room.ir.ch.${ch}`)}
                      </span>
                      {savedAs && (
                        <span className="flex items-center gap-1 text-ink-muted">
                          <CheckCircle2 size={12} className="text-ok shrink-0" aria-hidden="true" />
                          <span>{t("room.ir.savedAs", { name: savedAs })}</span>
                        </span>
                      )}
                    </div>
                    <IrOpRow pointId={p.id} no={no} ch={ch} ops={ops} t={t} />
                    {hasPhaseCap && (
                      <div className="flex flex-col gap-1" data-testid={`room-ir-min-${p.id}-${ch}`}>
                        <div className="flex flex-wrap items-center gap-x-3 gap-y-1 text-ink-muted">
                          <span title={t("room.ir.minPhaseHint")}>{t("room.ir.minPhase")}</span>
                          {savedMin && (
                            <span className="flex items-center gap-1">
                              <CheckCircle2 size={12} className="text-ok shrink-0" aria-hidden="true" />
                              <span>{t("room.ir.savedAs", { name: savedMin })}</span>
                            </span>
                          )}
                        </div>
                        <IrOpRow pointId={p.id} no={no} ch={ch} variant="min_phase" ops={minOps} t={t} />
                      </div>
                    )}
                  </div>
                );
              })
            )
          )}
        </div>
      )}
    </div>
  );
}
