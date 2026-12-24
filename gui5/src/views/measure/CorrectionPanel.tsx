import { useState } from "react";
import { AlertTriangle, CheckCircle2, ClipboardCheck, Download, HelpCircle, RotateCcw, Save } from "lucide-react";
import { PromptDialog } from "@/components/PromptDialog";
import { detailedSelectable } from "@/dsp/detailedCorrection";
import { saveCurrentRoomAsProfile, saveDetailedRoomAsProfile } from "@/dsp/importApply";
import { effectiveChoice, useDetailedStore } from "@/store/detailedStore";
import { fmtDb } from "@/views/measure/roomFormat";
import { useMeasureStore } from "@/views/measure/measureStore";
import { roomAppliedKey, useRoomPrimary } from "@/views/measure/roomPrimary";
import { triggerTextDownload } from "@/dsp/presets";
import { phoneNoticeKey, seriesUsesPhoneMic } from "@/dsp/storedMeasurement";
import {
  activeRoomResult,
  computeRoomPreampDb,
  ownEqBands,
  roomAnyOff,
  roomFilterCounts,
  roomSummedBoostDb,
} from "@/dsp/roomMath";
import { hasSubsonic1HzCap, subsonicRecommendation, subsonicRecState } from "@/dsp/subsonic";
import type { MeasurementResultMessage } from "@/ws/protocol";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { engineEqActive } from "@/store/roomAppliedPersist";
import { useSystemStore } from "@/store/systemStore";
import {
  hasRoomVerifyCap,
  roomCurveSmoothing,
  roomUndoTarget,
  useToolsStore,
  type RoomSmoothing,
  type RoomTargetModel,
} from "@/store/toolsStore";
import { SuggestedFilters } from "@/views/measure/SuggestedFilters";
import type { T } from "@/views/measure/useMeasureModel";

const signed = (v: number) => (v > 0 ? `+${v.toFixed(1)}` : v.toFixed(1));

/**
 * S2c: „Védő mélyvágás” – a motor javaslata a hangfal mért alsó pontjából (`recommended_subsonic_hz`). Csak
 * „subsonic_1hz” képességű motornál és nem nulla javaslatnál látszik. Magától soha nem állít be semmit: az
 * „Alkalmaz” gomb egy kattintással beállítja (a mostani Hz és mód visszavonható), a felirat pedig a motor jelentett
 * értékét mondja (nem a felület saját, még meg nem erősített értékét).
 */
function SubsonicRecommendationRow({ t, result }: { t: T; result: MeasurementResultMessage }) {
  const cap = useDspStore((s) => hasSubsonic1HzCap(s.caps));
  const engineHz = useDspStore((s) => s.subsonicEngineHz);
  const undo = useDspStore((s) => s.subsonicUndo);
  const apply = useDspStore((s) => s.applySubsonicRecommendation);
  const revert = useDspStore((s) => s.undoSubsonicRecommendation);
  // Telefonos ponttal a „hangfal alsó határa” a telefon útjának levágása is lehet: ilyenkor nincs javaslat. A korábban
  // alkalmazott mélyvágás visszavonása megmarad.
  const rec = seriesUsesPhoneMic(result) ? null : subsonicRecommendation(result);
  if (!cap || (!rec && undo === null)) return null;
  const state = !rec || engineHz === null ? null : subsonicRecState(engineHz, rec.hz);
  return (
    <div className="flex flex-col gap-1.5 border-t border-border pt-2" data-testid="subsonic-rec">
      <span className="font-medium text-ink">{t("subrec.title")}</span>
      {rec && (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="subsonic-rec-text">
          {rec.lowHz > 0
            ? t("subrec.text", { hz: rec.hz, low: Math.round(rec.lowHz) })
            : t("subrec.textNoLow", { hz: rec.hz })}
        </p>
      )}
      {state !== null && (
        <p className="m-0 text-[11px] text-ink" role="status" data-testid="subsonic-rec-state">
          {state === "set"
            ? t("subrec.stateSet")
            : state === "off"
              ? t("subrec.stateOff")
              : t(state === "higher" ? "subrec.stateHigher" : "subrec.stateLower", { cur: engineHz! })}
        </p>
      )}
      <div className={rec ? "grid grid-cols-2 gap-1.5" : "grid gap-1.5"}>
        {rec && (
          <button
            type="button"
            className="aq-btn h-[30px]"
            disabled={state === "set"}
            onClick={() => apply(rec.hz)}
            data-testid="btn-subsonic-rec-apply"
          >
            <CheckCircle2 size={13} aria-hidden="true" />
            <span className="truncate">{t("subrec.apply", { hz: rec.hz })}</span>
          </button>
        )}
        <button
          type="button"
          className="aq-btn h-[30px]"
          disabled={undo === null}
          onClick={revert}
          data-testid="btn-subsonic-rec-undo"
        >
          <RotateCcw size={13} aria-hidden="true" />
          <span className="truncate">
            {undo === null
              ? t("subrec.undo")
              : t("subrec.undoTo", { prev: undo.subsonicHz > 0 ? `${undo.subsonicHz} Hz` : t("subrec.off") })}
          </span>
        </button>
      </div>
      {rec && <p className="m-0 text-[11px] text-ink-subtle">{t("subrec.hint")}</p>}
    </div>
  );
}

/**
 * F3 „Szobakorrekció (EQ)” rész (korábban a dialógus 4–5. lépése): mód (csatornánként / közös), a három fő csúszka,
 * a javasolt szűrők kapcsolós listája, a haladó beállítások (célgörbe, simítás, töréspont, mérés mentése), valamint
 * alkalmazás, A/B, visszavonás és mentés profilként. Ugyanazokat a tárolóműveleteket hívja, mint a dialógus, így a motornak küldött
 * üzenetek sem változnak.
 */
export function CorrectionPanel({ t }: { t: T }) {
  const lang = useAppStore((s) => s.lang);
  const room = useToolsStore((s) => s.room);
  const toggleRoomBand = useToolsStore((s) => s.toggleRoomBand);
  const setAllRoomBandsOn = useToolsStore((s) => s.setAllRoomBandsOn);
  const setRoomEqMode = useToolsStore((s) => s.setRoomEqMode);
  const setRoomTargetPreset = useToolsStore((s) => s.setRoomTargetPreset);
  const updateRoomTune = useToolsStore((s) => s.updateRoomTune);
  const applyRoomCorrection = useToolsStore((s) => s.applyRoomCorrection);
  const undoRoomCorrection = useToolsStore((s) => s.undoRoomCorrection);
  const showToast = useSystemStore((s) => s.showToast);
  const openModal = useSystemStore((s) => s.openModal);
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
  // U3b: ellenőrző mérés csak „room_verify” képességű motorral (a régebbi a nyers pontokat cserélné le)
  const verifyCap = useDspStore((s) => hasRoomVerifyCap(s.caps));
  const eqOn = useDspStore((s) => s.modules.eq);
  const engineEq = useDspStore(engineEqActive);
  const eqBands = useDspStore((s) => s.bands);
  const eqBandsR = useDspStore((s) => s.bandsR);
  const eqSplit = useDspStore((s) => s.eqSplit);
  const undoTarget = roomUndoTarget(room);
  const [modeHelpOpen, setModeHelpOpen] = useState(false);
  const [advOpen, setAdvOpen] = useState(false);
  const [saveProfileOpen, setSaveProfileOpen] = useState(false);
  const primary = useRoomPrimary();
  const setProfileSavedKey = useMeasureStore((s) => s.setProfileSavedKey);
  // Részletes korrekció: a gombok a kiválasztott kártyáéi
  const detailedChosen = useDetailedStore((s) => effectiveChoice(s, room)) === "detailed";
  const detailedReady = useDetailedStore((s) => detailedSelectable(s.result) && !s.busy);
  const detailedBusy = useDetailedStore((s) => s.busy); // alkalmazás közben a visszavonás összeakadna vele
  const detailedError = useDetailedStore((s) => (s.listening === null ? s.actionError : null));
  const applyDetailed = useDetailedStore((s) => s.apply);
  const appliedDetailed = room.applied ? room.appliedDetailed : null;

  const result = room.result;
  if (!result) return <p className="m-0 text-[12px] text-ink-muted">{t("meas.eqNoResult")}</p>;

  const hasSplitOption =
    result.channel === "both" && Array.isArray(result.bands_left) && Array.isArray(result.bands_right);
  // Az alkalmazás a mért csatorna minden sávját lecseréli: a felhasználó saját sávjai is elvesznének
  const replaced =
    result.channel === "left" || !eqSplit ? eqBands : result.channel === "right" ? eqBandsR : [...eqBands, ...eqBandsR];
  const losesOwnBands = ownEqBands(replaced, room.appliedBands).length > 0;
  // Minden számítás a bekapcsolt szűrőkkel; az A/B-becslés az alkalmazáskor bekapcsoltakkal
  const active = activeRoomResult(result, room.bandOff);
  const filters = roomFilterCounts(result, room.eqMode, room.bandOff);
  // K30: telefonos ponttal nincs korrekció; a már élő korrekció A/B-je és visszavonása megmarad
  const phoneSeries = seriesUsesPhoneMic(result);
  const phoneKey = phoneSeries ? phoneNoticeKey(result) : null;
  const allOff = filters.total > 0 && filters.on === 0;
  const computedPreampDb = computeRoomPreampDb(active, room.eqMode, room.headroomDb);

  // Hangzást megőrző cél: a motor a mért görbéből készíti, ezért a mély/magas/töréspont csúszkának nincs hatása.
  // Kalibráció nélküli mérésnél ajánljuk, de magától soha nem kapcsol be. Visszatöltött mérésnél a hiányzó fájlnév nem
  // jelenti, hogy nem volt kalibráció; fájlból betöltött mérést a motor nem számol újra.
  const preserve = room.target === "room_preserve";
  const uncalibrated = !result.cal_file && !result.cal_id && !result.restored;

  const saveSession = () => {
    // U3d: a korrekciós simítás is a fájlba kerül (felület-szintű mező, mint az `eq_mode`; a motorhoz nem megy),
    // hogy betöltéskor a felirat igazat mondjon a görbék simításáról. Ismeretlennél (régi fájlból) nincs mező.
    const curSmoothing = roomCurveSmoothing(room);
    // N8: a mentés pillanatnyi állapota nem a mérés adata, a mikrofon azonosítójában pedig sorozatszám is lehet
    const { save_state: _saveState, restored: _restored, ...data } = result;
    const payload = {
      ...data,
      points: result.points?.map(({ mic_id: _micId, ...p }) => p),
      // A mikrofon azonosítója nem kerül a fájlba, ezért a sorozat telefonos voltát a meglévő `remote_mic` viszi
      remote_mic: seriesUsesPhoneMic(result) || undefined,
      cal_file: room.cal?.fileName ?? result.cal_file ?? null,
      eq_mode: room.eqMode,
      ...(curSmoothing !== null ? { correction_smoothing: curSmoothing } : {}),
      // A kikapcsolt szűrők sorszámai (felület-szintű mező); ha minden be van kapcsolva, a mező kimarad
      filters_off: roomAnyOff(room.bandOff) ? room.bandOff : undefined,
    };
    triggerTextDownload("aqulify_room_measurement.json", JSON.stringify(payload, null, 2));
  };

  return (
    <div className="flex flex-col gap-3 text-[12px]" data-testid="meas-eq">
      {hasSplitOption && !detailedChosen && (
        <div className="flex flex-col gap-1.5">
          <span className="text-ink-muted" data-testid="room-mode-label">
            {t("rw.modeLabel")}
          </span>
          <div className="flex items-center gap-1.5" data-testid="room-mode-row">
            <div className="aq-seg aq-seg-wrap flex-1" role="group" aria-label={t("rw.modeLabel")}>
              <button
                type="button"
                aria-pressed={room.eqMode === "split"}
                onClick={() => setRoomEqMode("split")}
                data-testid="btn-room-mode-split"
              >
                {t("rw.modeSplit")}
              </button>
              <button
                type="button"
                aria-pressed={room.eqMode === "common"}
                onClick={() => setRoomEqMode("common")}
                data-testid="btn-room-mode-common"
              >
                {t("rw.modeCommon")}
              </button>
            </div>
            <button
              type="button"
              className="aq-btn aq-btn-ghost h-6 w-6 shrink-0 p-0"
              onClick={() => setModeHelpOpen((v) => !v)}
              aria-expanded={modeHelpOpen}
              aria-label={t("rw.modeHelpBtn")}
              title={t("rw.modeHelpBtn")}
            >
              <HelpCircle size={13} aria-hidden="true" />
            </button>
          </div>
          {modeHelpOpen && <p className="m-0 text-[11px] text-ink-muted">{t("rw.modeHelpText")}</p>}
        </div>
      )}

      {preserve ? (
        <p className="m-0 text-[11px] text-ink-muted" data-testid="room-preserve-help">
          <span className="font-medium text-ink">{t("rw.targetPreserve")}</span>
          <br />
          {t("rw.preserveHelp")}
        </p>
      ) : (
        uncalibrated &&
        !phoneSeries &&
        !room.loadedFromFile && (
          <div className="flex flex-col gap-1.5" data-testid="room-preserve-rec">
            <p className="m-0 text-[11px] text-ink-muted">{t("rw.preserveRecText")}</p>
            <button
              type="button"
              className="aq-btn h-[30px]"
              onClick={() => setRoomTargetPreset("room_preserve")}
              data-testid="btn-room-preserve"
            >
              <span className="truncate">{t("rw.preserveRecBtn")}</span>
            </button>
          </div>
        )
      )}

      <div className="flex flex-col gap-2">
        <label className="flex flex-col gap-1">
          <span className="flex justify-between">
            <span className="text-ink-muted">{t("rw.bass")}</span>
            <span className="font-mono tabular-nums">{signed(room.bassDb)} dB</span>
          </span>
          <input
            type="range"
            className="aq-range"
            min={-6}
            max={10}
            step={0.5}
            value={room.bassDb}
            disabled={preserve}
            onChange={(e) => updateRoomTune({ bassDb: Number(e.target.value) }, true)}
            data-testid="room-bass-slider"
          />
        </label>
        <label className="flex flex-col gap-1">
          <span className="flex justify-between">
            <span className="text-ink-muted">{t("rw.treble")}</span>
            <span className="font-mono tabular-nums">{signed(room.trebleDb)} dB</span>
          </span>
          <input
            type="range"
            className="aq-range"
            min={-6}
            max={3}
            step={0.5}
            value={room.trebleDb}
            disabled={preserve}
            onChange={(e) => updateRoomTune({ trebleDb: Number(e.target.value) }, true)}
            data-testid="room-treble-slider"
          />
        </label>
        {!detailedChosen && <label className="flex flex-col gap-1">
          <span className="flex justify-between">
            <span className="text-ink-muted">{t("rw.headroom")}</span>
            <span className="font-mono tabular-nums">{room.headroomDb.toFixed(1)} dB</span>
          </span>
          <input
            type="range"
            className="aq-range"
            min={-12}
            max={-1}
            step={0.5}
            value={room.headroomDb}
            onChange={(e) => updateRoomTune({ headroomDb: Number(e.target.value) }, false)}
            data-testid="room-headroom-slider"
          />
        </label>}
      </div>

      {!phoneSeries && !detailedChosen && (
        <SuggestedFilters
          t={t}
          lang={lang}
          result={result}
          eqMode={room.eqMode}
          off={room.bandOff}
          boostDb={roomSummedBoostDb(active, room.eqMode)}
          preampDb={computedPreampDb}
          onToggle={toggleRoomBand}
          onAllOn={setAllRoomBandsOn}
        />
      )}

      <div className="flex flex-col gap-1.5">
        <p
          id="room-apply-help"
          className="m-0 text-[11px] text-ink-muted"
          role={allOff || phoneKey ? "status" : undefined}
          data-testid="room-apply-help"
        >
          {t(phoneKey ?? (detailedChosen ? "rw.det.help" : allOff ? "rw.filtersAllOff" : "rw.applyHelp"))}
        </p>
        {detailedChosen && detailedError && (
          <p className="m-0 text-[11px] text-warn" role="alert" data-testid="room-detailed-error">
            {t(`res.listen.err.${detailedError}`)}
          </p>
        )}
        {losesOwnBands && !allOff && !phoneSeries && !detailedChosen && (
          <div
            className="flex items-center gap-2 p-2 rounded-sm border border-warn/60 bg-warn/15 text-ink text-[11px]"
            role="status"
            data-testid="room-apply-own-bands"
          >
            <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
            <span>{t("rw.applyReplacesBands")}</span>
          </div>
        )}
        <div className="grid grid-cols-2 gap-1.5">
          <button
            type="button"
            className={`aq-btn ${primary === "apply" ? "aq-btn-primary" : ""} h-[30px] text-[12px]`}
            disabled={phoneSeries || (detailedChosen ? !detailedReady : allOff)}
            aria-describedby="room-apply-help"
            onClick={() => (detailedChosen ? void applyDetailed() : applyRoomCorrection(computedPreampDb))}
            data-testid="btn-room-apply"
          >
            <CheckCircle2 size={13} aria-hidden="true" />
            <span>{t(detailedChosen ? "rw.det.applyBtn" : "room.applyBtn")}</span>
          </button>
          {/* G4-1b: az eredeti / korrigált váltás egy helyen van, az Eredmény oldalon a grafikonok alatt (RoomListenBar) */}
          <button
            type="button"
            className="aq-btn h-[30px] text-[12px]"
            disabled={undoTarget === null || detailedBusy}
            onClick={undoRoomCorrection}
            data-testid="btn-room-undo"
          >
            <RotateCcw size={13} aria-hidden="true" />
            {/* D4: körönként lép vissza; a felirat mondja, hová */}
            <span>
              {undoTarget?.kind === "round" ? t("verify.undoToRound", { round: undoTarget.round }) : t("room.undoBtn")}
            </span>
          </button>
          <button
            type="button"
            className={`aq-btn ${primary === "save" ? "aq-btn-primary" : ""} h-[30px] text-[12px]`}
            disabled={!room.applied || phoneSeries}
            onClick={() => setSaveProfileOpen(true)}
            data-testid="btn-room-save-profile"
          >
            <Save size={13} aria-hidden="true" />
            <span className="truncate">{t("room.saveProfileBtn")}</span>
          </button>
        </div>
        {room.applied && (
          <div className="rounded-sm border border-ok/60 bg-ok/15 p-2 text-ink flex flex-col gap-1" role="status">
            <span>
              {appliedDetailed
                ? t("rw.det.applied", { db: fmtDb(appliedDetailed.gainCostDb, lang) })
                : (room.appliedPreampDb ?? 0) === 0
                ? t("rw.appliedCutOnly")
                : t("rw.appliedWithPreamp", { preamp: (room.appliedPreampDb ?? 0).toFixed(1) })}
            </span>
          </div>
        )}
      </div>

      <SubsonicRecommendationRow t={t} result={result} />

      {/* U3b: ellenőrző mérés a mostani korrekcióval (a párbeszédablak 3. lépése, ellenőrző módban) */}
      <div className="flex flex-col gap-1.5 border-t border-border pt-2" data-testid="room-verify-entry">
        {verifyCap ? (
          <>
            {appliedDetailed ? (
              <p className="m-0 text-[11px] text-ink-muted" data-testid="room-verify-detailed">
                {t("verify.detailedNoRefine")}
              </p>
            ) : !eqOn ? (
              <p className="m-0 text-[11px] text-ink-muted" data-testid="room-verify-eq-off">
                {t("verify.eqOff")}
              </p>
            ) : (
              !room.applied && (
                <p className="m-0 text-[11px] text-ink-muted" data-testid="room-verify-not-applied">
                  {engineEq ? t("verify.engineEqUnknown") : t("verify.notApplied")}
                </p>
              )
            )}
            <button
              type="button"
              className={`aq-btn ${primary === "verify" ? "aq-btn-primary" : ""} h-[30px]`}
              disabled={room.sweepRunning}
              onClick={() => {
                setRoomVerifyMode(true);
                openModal("roomCorrection");
              }}
              data-testid="btn-room-verify-open"
            >
              <ClipboardCheck size={13} aria-hidden="true" />
              <span>{t("verify.openBtn")}</span>
            </button>
          </>
        ) : (
          <p className="m-0 text-[11px] text-ink-muted" data-testid="room-verify-unsupported">
            {t("verify.errUnsupported")}
          </p>
        )}
      </div>

      <div className="border-t border-border pt-2">
        <button
          type="button"
          className="aq-btn aq-btn-ghost h-[26px] px-1 text-[11px]"
          onClick={() => setAdvOpen((v) => !v)}
          aria-expanded={advOpen}
          data-testid="btn-room-adv-toggle"
        >
          <span>{t("rw.advancedToggle")}</span>
        </button>
        {advOpen && (
          <div className="flex flex-col gap-2.5 mt-2">
            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("rw.targetModelLabel")}</span>
              <select
                className="aq-select w-full"
                value={room.target}
                onChange={(e) => setRoomTargetPreset(e.target.value as RoomTargetModel)}
                data-testid="room-target-select"
              >
                <option value="room_balanced">{t("rw.targetBalanced")}</option>
                <option value="room_warm">{t("rw.targetWarm")}</option>
                <option value="flat">{t("rw.targetFlat")}</option>
                <option value="room_preserve">{t(uncalibrated ? "rw.targetPreserveRec" : "rw.targetPreserve")}</option>
              </select>
            </label>
            <label className="flex flex-col gap-1">
              <span className="text-ink-muted">{t("meas.correctionSmoothingLabel")}</span>
              <select
                className="aq-select w-full"
                value={String(room.smoothing)}
                onChange={(e) => {
                  const raw = e.target.value;
                  const val: RoomSmoothing = raw === "var" ? "var" : (Number(raw) as 1 | 3 | 6 | 12);
                  updateRoomTune({ smoothing: val }, true);
                }}
                data-testid="room-smoothing-select"
              >
                <option value="var">{t("rw.smoothVar")}</option>
                <option value="1">1/1 oct</option>
                <option value="3">1/3 oct</option>
                <option value="6">1/6 oct</option>
                <option value="12">1/12 oct</option>
              </select>
            </label>
            <label className="flex flex-col gap-1">
              <span className="flex justify-between">
                <span className="text-ink-muted">{t("rw.kneeLabel")}</span>
                <span className="font-mono tabular-nums">{room.kneeHz} Hz</span>
              </span>
              <input
                type="range"
                className="aq-range"
                min={60}
                max={250}
                step={10}
                value={room.kneeHz}
                disabled={preserve}
                onChange={(e) => updateRoomTune({ kneeHz: Number(e.target.value) }, true)}
                data-testid="room-knee-slider"
              />
            </label>
            <button
              type="button"
              className="aq-btn h-[26px] w-full text-[11px]"
              onClick={saveSession}
              data-testid="btn-room-save-session"
            >
              <Download size={12} aria-hidden="true" />
              <span>{t("rw.saveSession")}</span>
            </button>
          </div>
        )}
      </div>

      <PromptDialog
        open={saveProfileOpen}
        onOpenChange={setSaveProfileOpen}
        title={t("room.saveProfileBtn")}
        initialValue={t("rw.defaultProfileName")}
        confirmLabel={t("lib.save")}
        onSubmit={(name) => {
          const saved = appliedDetailed ? saveDetailedRoomAsProfile(name, appliedDetailed) : saveCurrentRoomAsProfile(name);
          setProfileSavedKey(roomAppliedKey(useToolsStore.getState().room));
          showToast(t("lib.saved", { name: saved }), "ok");
        }}
      />
    </div>
  );
}
