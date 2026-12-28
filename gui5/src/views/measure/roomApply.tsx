import { useMemo, useState } from "react";
import { AlertTriangle, CheckCircle2, RotateCcw, Save, SlidersHorizontal } from "lucide-react";
import { ReasonButton } from "@/components/ReasonButton";
import { detailedSelectable } from "@/dsp/detailedCorrection";
import { activeRoomResult, computeRoomPreampDb, ownEqBands, roomFilterCounts } from "@/dsp/roomMath";
import { phoneNoticeKey, seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import { clampSubsonicHz, hasSubsonic1HzCap, subsonicCardInfo, subsonicSeriesKey } from "@/dsp/subsonic";
import { effectiveChoice, useDetailedStore } from "@/store/detailedStore";
import { useAppStore } from "@/store/appStore";
import { saveLoadedIrAsProfile, useDspStore } from "@/store/dspStore";
import { useInspectorDockStore } from "@/store/inspectorDockStore";
import { convolverBlock, type ConvolverBlock } from "@/store/roomConvolver";
import { roomUndoTarget, useToolsStore } from "@/store/toolsStore";
import { effectiveSubsonicSelection, useMeasureStore } from "@/views/measure/measureStore";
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
  // A Convolverben lévő szűrő elveszne: a Részletes addig nem alkalmazható, és a felület már előre mondja, miért
  const ir = useDspStore((s) => s.ir);
  const irBlock = useMemo(() => convolverBlock(ir), [ir]);
  const detailedBlocked = detailedChosen ? irBlock : null;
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
    /** A Convolver el nem mentett szűrője miatt nem alkalmazható (csak a kiválasztott Részletesnél). */
    detailedBlocked,
    allOff,
    preampDb,
    undoTarget,
    canApply: Boolean(result) && !(phoneSeries || (detailedChosen ? !detailedReady || detailedBlocked !== null : allOff)),
    canUndo: undoTarget !== null && !detailedBusy,
    /** Az alkalmazás gombja alatti magyarázat kulcsa (telefonos sorozat, részletes korrekció, minden szűrő kikapcsolva). */
    helpKey: phoneKey ?? (detailedBlocked ? `res.listen.err.${detailedBlocked}` : detailedChosen ? "rw.det.help" : allOff ? "rw.filtersAllOff" : "rw.applyHelp"),
    /** Figyelmeztetés kell: az alkalmazás a felhasználó saját EQ-sávjait is lecserélné. */
    warnOwnBands: losesOwnBands && !allOff && !phoneSeries && !detailedChosen,
    applyLabelKey: detailedChosen ? "rw.det.applyBtn" : "room.applyBtn",
    apply: () => {
      if (!result) return;
      const seriesKey = subsonicSeriesKey(result);
      const dsp = useDspStore.getState();
      const mState = useMeasureStore.getState();
      const sel = effectiveSubsonicSelection(mState, seriesKey);
      const info = subsonicCardInfo(result);
      // A választás csak a felület állapota; ha nem „Nem”, a korrekcióval együtt egyetlen set_mono megy ki.
      // A „Nem” soha nem kapcsol ki már szóló mélyvágást.
      const pendingSubHz =
        !phoneSeries && hasSubsonic1HzCap(dsp.caps)
          ? sel.choice === "recommended" && info?.rec
            ? info.rec.hz
            : sel.choice === "custom" || sel.customOpen
              ? clampSubsonicHz(sel.customHz)
              : 0
          : 0;
      const commitSubsonic = () => {
        if (pendingSubHz > 0) {
          useDspStore.getState().applySubsonicRecommendation(pendingSubHz, { withRoom: true });
        }
        useMeasureStore.getState().resetSubsonicChoice();
      };
      if (detailedChosen) {
        // Sikertelen Részletes alkalmazásnál a mélyvágás sem megy ki
        void applyDetailed().then((ok) => {
          if (ok) commitSubsonic();
        });
      } else {
        const ending = useDetailedStore.getState().endListening();
        const runSimple = () => {
          applyRoomCorrection(preampDb);
          if (useToolsStore.getState().room.applied) commitSubsonic();
        };
        if (ending) void ending.then(runSimple);
        else runSimple();
      }
    },
    undo: () => {
      const isRound = undoTarget?.kind === "round";
      undo();
      // Körönkénti visszalépésnél a mélyvágás marad; az alapkorrekció visszavonásánál csak akkor áll vissza,
      // ha vele együtt ment be és közben nem állították át máshol.
      if (!isRound) {
        const dsp = useDspStore.getState();
        if (dsp.subsonicUndo?.withRoom) {
          dsp.undoSubsonicRecommendation();
        }
      }
    },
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
      {/* Az el nem mentett szűrő okát és a mentés gombját ugyanez a kártya már a három állás alatt mutatja */}
      {!a.canApply && !a.detailedBlocked && (
        <p className="aq-res-apply-note" role="status" id="res-apply-help" data-testid="res-apply-help">
          {t(a.helpKey)}
        </p>
      )}
      <div className="aq-res-apply-btns">
        <button
          type="button"
          className={`aq-btn ${a.primary === "apply" && panelHidden ? "aq-btn-primary" : ""}`}
          disabled={!a.canApply}
          aria-describedby={a.canApply ? undefined : a.detailedBlocked ? "res-listen-note" : "res-apply-help"}
          onClick={a.apply}
          data-testid="btn-res-apply"
        >
          <CheckCircle2 size={13} aria-hidden="true" />
          <span>{t(a.applyLabelKey)}</span>
        </button>
        <ReasonButton className="aq-btn" reason={!a.canUndo ? t("why.nothingToUndo") : null} onClick={a.undo} data-testid="btn-res-undo">
          <RotateCcw size={13} aria-hidden="true" />
          {/* D4: körönként lép vissza; a felirat mondja, hová */}
          <span>
            {a.undoTarget?.kind === "round" ? t("verify.undoToRound", { round: a.undoTarget.round }) : t("room.undoBtn")}
          </span>
        </ReasonButton>
      </div>
    </div>
  );
}

/** A Convolver el nem mentett szűrőjének megoldása egy kattintással: mentés profilba, vagy ha itt nincs meg az adata, a Convolver. */
export function UnsavedIrFix({ t, block, id }: { t: T; block: ConvolverBlock; id: string }) {
  const [saving, setSaving] = useState(false);
  const connected = useAppStore((s) => s.connectionPhase === "connected");
  const setActiveView = useAppStore((s) => s.setActiveView);
  const setSelectedModule = useDspStore((s) => s.setSelectedModule);
  if (block === "unsavedIrNoData")
    return (
      <button
        type="button"
        className="aq-btn self-start"
        onClick={() => {
          setSelectedModule("convolver");
          setActiveView("sound");
        }}
        data-testid={`${id}-open`}
      >
        <SlidersHorizontal size={13} aria-hidden="true" />
        <span>{t("res.listen.openConvolver")}</span>
      </button>
    );
  return (
    <button
      type="button"
      className="aq-btn self-start"
      disabled={saving || !connected}
      onClick={() => {
        setSaving(true);
        void saveLoadedIrAsProfile().then(() => setSaving(false));
      }}
      data-testid={`${id}-save`}
    >
      <Save size={13} aria-hidden="true" />
      <span>{t("res.listen.saveIr")}</span>
    </button>
  );
}
