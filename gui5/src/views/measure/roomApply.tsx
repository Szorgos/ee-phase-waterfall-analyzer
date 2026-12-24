import { AlertTriangle, CheckCircle2, RotateCcw } from "lucide-react";
import { detailedSelectable } from "@/dsp/detailedCorrection";
import { activeRoomResult, computeRoomPreampDb, ownEqBands, roomFilterCounts } from "@/dsp/roomMath";
import { phoneNoticeKey, seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import { effectiveChoice, useDetailedStore } from "@/store/detailedStore";
import { useDspStore } from "@/store/dspStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import { roomUndoTarget, useToolsStore } from "@/store/toolsStore";
import { useRoomPrimary } from "@/views/measure/roomPrimary";
import type { T } from "@/views/measure/useMeasureModel";

/**
 * A szobakorrekció alkalmazásának és visszavonásának egyetlen forrása: ugyanazt a műveletet és állapotot adja az
 * oldalsó panel („Szobakorrekció (EQ)”) és az Eredmény oldal „Hallgasd meg” kártyája gombjainak.
 */
export function useRoomApply() {
  const room = useToolsStore((s) => s.room);
  const applyRoomCorrection = useToolsStore((s) => s.applyRoomCorrection);
  const undo = useToolsStore((s) => s.undoRoomCorrection);
  const eqBands = useDspStore((s) => s.bands);
  const eqBandsR = useDspStore((s) => s.bandsR);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const primary = useRoomPrimary();
  // Részletes korrekció: a gombok a kiválasztott kártyáéi
  const detailedChosen = useDetailedStore((s) => effectiveChoice(s, room)) === "detailed";
  const detailedReady = useDetailedStore((s) => detailedSelectable(s.result) && !s.busy);
  // Alkalmazás közben a visszavonás összeakadna vele
  const detailedBusy = useDetailedStore((s) => s.busy);
  const applyDetailed = useDetailedStore((s) => s.apply);
  const undoTarget = roomUndoTarget(room);
  const result = room.result;

  const active = result ? activeRoomResult(result, room.bandOff) : null;
  const filters = result ? roomFilterCounts(result, room.eqMode, room.bandOff) : { total: 0, on: 0 };
  // K30: telefonos ponttal nincs korrekció; a már élő korrekció visszavonása megmarad
  const phoneSeries = result ? seriesUsesPhoneMic(result) : false;
  const phoneKey = result && phoneSeries ? phoneNoticeKey(result) : null;
  const allOff = filters.total > 0 && filters.on === 0;
  const preampDb = active ? computeRoomPreampDb(active, room.eqMode, room.headroomDb) : 0;
  // Az alkalmazás a mért csatorna minden sávját lecseréli: a felhasználó saját sávjai is elvesznének
  const replaced = !result
    ? []
    : result.channel === "left" || !eqSplit
      ? eqBands
      : result.channel === "right"
        ? eqBandsR
        : [...eqBands, ...eqBandsR];
  const losesOwnBands = ownEqBands(replaced, room.appliedBands).length > 0;

  return {
    hasResult: result !== null && result !== undefined,
    primary,
    detailedChosen,
    phoneSeries,
    allOff,
    preampDb,
    undoTarget,
    canApply: Boolean(result) && !(phoneSeries || (detailedChosen ? !detailedReady : allOff)),
    canUndo: undoTarget !== null && !detailedBusy,
    /** Az alkalmazás gombja alatti magyarázat kulcsa (telefonos sorozat, részletes korrekció, minden szűrő kikapcsolva). */
    helpKey: phoneKey ?? (detailedChosen ? "rw.det.help" : allOff ? "rw.filtersAllOff" : "rw.applyHelp"),
    /** Figyelmeztetés kell: az alkalmazás a felhasználó saját EQ-sávjait is lecserélné. */
    warnOwnBands: losesOwnBands && !allOff && !phoneSeries && !detailedChosen,
    applyLabelKey: detailedChosen ? "rw.det.applyBtn" : "room.applyBtn",
    apply: () => {
      if (!result) return;
      if (detailedChosen) void applyDetailed();
      else applyRoomCorrection(preampDb);
    },
    undo,
  };
}

/**
 * „Korrekció alkalmazása” és „Visszavonás” az Eredmény oldal „Hallgasd meg” kártyáján (A terv). A panel gombjaival
 * közös forrásból (`useRoomApply`) dolgozik; a panel becsukva is elérhetővé teszi a két műveletet.
 */
export function RoomApplyRow({ t }: { t: T }) {
  const a = useRoomApply();
  // Egy nézetben egy kiemelt gomb van: a kártyáé csak akkor kiemelt, ha a panel (és vele a panel gombja) nem látszik
  const panelHidden = useInspectorDockStore((s) => s.panelHidden);
  if (!a.hasResult) return null;
  return (
    <div className="aq-res-apply" data-testid="res-apply">
      {a.warnOwnBands && (
        <p className="aq-res-apply-warn" role="status" data-testid="res-apply-own-bands">
          <AlertTriangle size={13} aria-hidden="true" />
          <span>{t("rw.applyReplacesBands")}</span>
        </p>
      )}
      {!a.canApply && (
        <p className="aq-res-apply-note" role="status" id="res-apply-help" data-testid="res-apply-help">
          {t(a.helpKey)}
        </p>
      )}
      <div className="aq-res-apply-btns">
        <button
          type="button"
          className={`aq-btn ${a.primary === "apply" && panelHidden ? "aq-btn-primary" : ""}`}
          disabled={!a.canApply}
          aria-describedby={a.canApply ? undefined : "res-apply-help"}
          onClick={a.apply}
          data-testid="btn-res-apply"
        >
          <CheckCircle2 size={13} aria-hidden="true" />
          <span>{t(a.applyLabelKey)}</span>
        </button>
        <button type="button" className="aq-btn" disabled={!a.canUndo} onClick={a.undo} data-testid="btn-res-undo">
          <RotateCcw size={13} aria-hidden="true" />
          {/* D4: körönként lép vissza; a felirat mondja, hová */}
          <span>
            {a.undoTarget?.kind === "round" ? t("verify.undoToRound", { round: a.undoTarget.round }) : t("room.undoBtn")}
          </span>
        </button>
      </div>
    </div>
  );
}
