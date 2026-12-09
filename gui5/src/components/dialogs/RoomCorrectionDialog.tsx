import { useEffect, useRef, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import {
  Activity,
  AlertTriangle,
  ArrowLeft,
  ArrowRight,
  CheckCircle2,
  Download,
  HelpCircle,
  Mic,
  Play,
  RotateCcw,
  Save,
  Square,
  Trash2,
  Upload,
  Volume2,
  X,
} from "lucide-react";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { PromptDialog } from "@/components/PromptDialog";
import { RoomCurveCanvas } from "@/components/dialogs/RoomCurveCanvas";
import { RoomAnalysisPanel } from "@/components/dialogs/RoomAnalysisPanel";
import { RoomIrPanel } from "@/components/dialogs/RoomIrPanel";
import { saveCurrentRoomAsProfile } from "@/dsp/importApply";
import { triggerTextDownload } from "@/dsp/presets";
import { computeRoomAbMidbandDeltaDb, computeRoomPreampDb } from "@/dsp/roomMath";
import { translate } from "@/i18n";
import { useAppStore } from "@/store/appStore";
import { useSystemStore } from "@/store/systemStore";
import {
  useToolsStore,
  type RoomChannel,
  type RoomEqMode,
  type RoomSmoothing,
  type RoomTargetModel,
} from "@/store/toolsStore";
import { ensureImportParserLoaded } from "@/utils/sharedScripts";
import type { MeasurementResultMessage } from "@/ws/protocol";

const STEPS = [
  { id: 1 as const, key: "room.step1Title" },
  { id: 2 as const, key: "room.step2Title" },
  { id: 3 as const, key: "room.step3Title" },
  { id: 4 as const, key: "room.step4Title" },
  { id: 5 as const, key: "room.step5Title" },
];

const ERROR_KEY_MAP: Record<string, string> = {
  NOT_IMPLEMENTED: "rw.notImplemented",
  BUSY: "rw.errBusy",
  UNAUTHORIZED: "rw.errUnauthorized",
  NO_INPUT_DEVICE: "rw.errNoDevice",
  MIC_no_device: "rw.errNoDevice",
  MIC_busy: "rw.errBusy",
  MIC_permission: "rw.errPermission",
  MIC_format: "rw.errMicFormat",
  MIC_TOO_QUIET: "rw.errTooQuiet",
  MIC_CLIPPING: "rw.errClipping",
  NOISY_ROOM: "rw.errNoisy",
  NO_SIGNAL: "rw.errNoSignal",
  PLAYBACK_FAILED: "rw.errPlayback",
  INVALID_CAL: "rw.calErrUnparsable",
};

/**
 * Szobakorrekció 5 lépéses dialógus (F-063 – F-067).
 * - 1366×768-on elfér görgetés nélkül; a lépéstartalom önállóan görget (`overflow-y-auto`).
 * - A mérést és korrekció-számítást kizárólag a motor végzi (`measurement_*` üzenetek).
 * - Kalibráció mikrofononként megmarad (F-063).
 * - R2 (`scaleX`), R8 (`tabular-nums`), R11 (Base UI Dialog), R12 (AlertDialog/PromptDialog), R15 (ikon+szöveg).
 */
export function RoomCorrectionDialog() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");

  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const showToast = useSystemStore((s) => s.showToast);

  const room = useToolsStore((s) => s.room);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  const selectRoomMic = useToolsStore((s) => s.selectRoomMic);
  const setRoomChannel = useToolsStore((s) => s.setRoomChannel);
  const setRoomCal = useToolsStore((s) => s.setRoomCal);
  const setRoomLevelDb = useToolsStore((s) => s.setRoomLevelDb);
  const startLevelCheck = useToolsStore((s) => s.startLevelCheck);
  const stopLevelCheck = useToolsStore((s) => s.stopLevelCheck);
  const startMeasurement = useToolsStore((s) => s.startMeasurement);
  const stopMeasurement = useToolsStore((s) => s.stopMeasurement);
  const prepareNextPoint = useToolsStore((s) => s.prepareNextPoint);
  const deleteMeasurementPoint = useToolsStore((s) => s.deleteMeasurementPoint);
  const setRoomEqMode = useToolsStore((s) => s.setRoomEqMode);
  const setRoomTargetPreset = useToolsStore((s) => s.setRoomTargetPreset);
  const updateRoomTune = useToolsStore((s) => s.updateRoomTune);
  const loadSavedMeasurement = useToolsStore((s) => s.loadSavedMeasurement);
  const applyRoomCorrection = useToolsStore((s) => s.applyRoomCorrection);
  const toggleRoomAbCompare = useToolsStore((s) => s.toggleRoomAbCompare);
  const undoRoomCorrection = useToolsStore((s) => s.undoRoomCorrection);
  const setRoomReverbMode = useToolsStore((s) => s.setRoomReverbMode);

  const [helpOpen, setHelpOpen] = useState(false);
  const [modeHelpOpen, setModeHelpOpen] = useState(false);
  const [advOpen, setAdvOpen] = useState(false);
  const [deletePointId, setDeletePointId] = useState<number | null>(null);
  const [saveProfileOpen, setSaveProfileOpen] = useState(false);
  const calInputRef = useRef<HTMLInputElement | null>(null);
  const sessionInputRef = useRef<HTMLInputElement | null>(null);

  const open = activeModal === "roomCorrection";
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  // Közös import_parser előtöltése kalibrációs fájlhoz
  useEffect(() => {
    if (open) void ensureImportParserLoaded();
  }, [open]);

  const handleClose = () => {
    if (room.levelCheckRunning) stopLevelCheck();
    if (room.sweepRunning) stopMeasurement();
    closeModal();
  };

  const handleCalFile = async (file: File | null) => {
    if (!file) return;
    const api = await ensureImportParserLoaded();
    if (!api) return;
    const text = await file.text();
    const parsed = api.parseMicCalibration(text, file.name);
    if (!parsed.ok) {
      const errCode = parsed.error || "unparsable";
      const errKey =
        errCode === "empty"
          ? "rw.calErrEmpty"
          : errCode === "tooFewPoints"
            ? "rw.calErrFew"
            : errCode === "notIncreasing"
              ? "rw.calErrOrder"
              : errCode === "outOfFreqRange"
                ? "rw.calErrFreq"
                : errCode === "outOfGainRange"
                  ? "rw.calErrGain"
                  : "rw.calErrFormat";
      const msg = `${t(errKey)}${room.cal ? ` (${t("rw.calKeptPrevious", { file: room.cal.fileName })})` : ""}`;
      setRoomCal(room.cal, msg);
      return;
    }
    setRoomCal({ fileName: file.name, parsed }, null);
  };

  const handleLoadSessionFile = async (file: File | null) => {
    if (!file) return;
    try {
      const raw = JSON.parse(await file.text()) as MeasurementResultMessage & {
        eq_mode?: RoomEqMode;
      };
      if (!Array.isArray(raw.freqs) || !Array.isArray(raw.measured_dbs)) {
        showToast(t("rw.invalidSession"), "error");
        return;
      }
      loadSavedMeasurement(raw, raw.eq_mode);
    } catch {
      showToast(t("rw.invalidSession"), "error");
    }
  };

  const handleSaveSessionFile = () => {
    if (!room.result) return;
    const payload = {
      ...room.result,
      cal_file: room.cal?.fileName ?? room.result.cal_file ?? null,
      eq_mode: room.eqMode,
    };
    triggerTextDownload("aqulify_room_measurement.json", JSON.stringify(payload, null, 2));
  };

  const micUnavailable =
    room.selectedMicId !== "default" &&
    room.inputs.length > 0 &&
    !room.inputs.some((d) => d.id === room.selectedMicId);

  const levelValDb = room.micHoldDb ?? room.micPeakDb;
  const levelNorm =
    levelValDb !== null ? Math.max(0, Math.min(1, (levelValDb + 60) / 60)) : 0;
  const levelZone: "idle" | "low" | "ok" | "high" =
    levelValDb === null ? "idle" : levelValDb < -40 ? "low" : levelValDb <= -6 ? "ok" : "high";

  const hasSplitOption =
    room.result?.channel === "both" &&
    Array.isArray(room.result.bands_left) &&
    Array.isArray(room.result.bands_right);

  const computedPreampDb = computeRoomPreampDb(room.result, room.eqMode, room.headroomDb);
  const abMidbandDelta = computeRoomAbMidbandDeltaDb(
    room.result,
    room.eqMode,
    room.appliedPreampDb ?? computedPreampDb
  );

  const calAngle = room.cal?.parsed.calAngle ?? room.cal?.parsed.angle ?? null;
  const calSummary = room.cal
    ? calAngle !== null
      ? t("rw.step3CalFileAngle", { file: room.cal.fileName, angle: calAngle })
      : t("rw.step3CalFile", { file: room.cal.fileName })
    : t("rw.step3CalNone");

  const measureErrText = room.measureError
    ? translate(lang, ERROR_KEY_MAP[room.measureError] ?? "") || room.measureError
    : null;

  const canGoNext =
    room.step === 1 ||
    room.step === 2 ||
    (room.step === 3 && room.result !== null) ||
    (room.step === 4 && room.result !== null);

  return (
    <Dialog.Root open={open} onOpenChange={(o) => !o && handleClose()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        <Dialog.Popup
          className="aq-dialog-popup aq-dialog-popup-wide flex flex-col max-h-[88vh]"
          data-testid="dialog-room-correction"
        >
          {/* Fejléc */}
          <div className="flex items-center justify-between gap-2 pb-2.5 border-b border-border shrink-0">
            <div className="flex items-center gap-2 min-w-0">
              <Activity size={16} className="text-accent shrink-0" aria-hidden="true" />
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink truncate">
                {t("room.wizardTitle")}
              </Dialog.Title>
            </div>
            <div className="flex items-center gap-1.5 shrink-0">
              <button
                type="button"
                className={`aq-btn aq-btn-ghost h-[28px] px-2 text-[11px] ${helpOpen ? "aq-btn-active" : ""}`}
                onClick={() => setHelpOpen((v) => !v)}
                aria-expanded={helpOpen}
                aria-label={t("rw.helpBtn")}
                title={t("rw.helpBtn")}
              >
                <HelpCircle size={14} aria-hidden="true" />
              </button>
              <button
                type="button"
                className="aq-btn aq-btn-ghost h-[28px] px-2"
                onClick={handleClose}
                aria-label={t("common.close")}
              >
                <X size={14} aria-hidden="true" />
              </button>
            </div>
          </div>

          {/* 5 lépéses állapotjelző (R15: aria-current="step" + szám + cím) */}
          <nav
            className="grid grid-cols-5 gap-1.5 py-2.5 border-b border-border shrink-0"
            aria-label={t("room.wizardTitle")}
          >
            {STEPS.map((st) => {
              const active = room.step === st.id;
              const locked = (st.id === 4 || st.id === 5) && !room.result;
              return (
                <button
                  key={st.id}
                  type="button"
                  disabled={locked}
                  aria-current={active ? "step" : undefined}
                  onClick={() => setRoomStep(st.id)}
                  className={`flex items-center gap-1.5 px-2 py-1.5 rounded-sm border text-[11px] text-start transition-colors cursor-pointer disabled:opacity-45 disabled:cursor-not-allowed ${
                    active
                      ? "border-accent bg-accent/15 text-ink font-semibold"
                      : "border-border bg-surface-0 text-ink-muted hover:bg-surface-2"
                  }`}
                  data-testid={`room-step-pill-${st.id}`}
                >
                  <span className="truncate">{t(st.key)}</span>
                </button>
              );
            })}
          </nav>

          {/* Önállóan görgethető lépéstartalom (1366×768-on nem lóg ki!) */}
          <div className="flex-1 min-h-0 overflow-y-auto py-3 pe-1 flex flex-col gap-3 text-[12px]">
            {/* Lenyitható mérési súgó (F-063) */}
            {helpOpen && (
              <div className="rounded-sm border border-border bg-surface-0 p-3 flex flex-col gap-2 text-[11px] text-ink-muted">
                <strong className="text-ink text-[12px]">{t("rw.helpTitle")}</strong>
                <div>
                  <strong className="text-ink">{t("rw.helpMicH")}:</strong> {t("rw.helpMicP")}
                </div>
                <div>
                  <strong className="text-ink">{t("rw.helpPointsH")}:</strong> {t("rw.helpPointsP")}
                </div>
                <div>
                  <strong className="text-ink">{t("rw.helpPrepH")}:</strong> {t("rw.helpPrepP")}
                </div>
                <div>
                  <strong className="text-ink">{t("rw.helpLimitsH")}:</strong> {t("rw.helpLimitsP")}
                </div>
              </div>
            )}

            {/* === 1. LÉPÉS: Mikrofon és kalibráció (F-063) === */}
            {room.step === 1 && (
              <div className="flex flex-col gap-3" data-testid="room-step-1">
                {!room.devicesAvailable && (
                  <div className="flex items-center gap-2 p-2.5 rounded-sm border border-warn/60 bg-warn/15 text-ink">
                    <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
                    <span>{t("rw.notImplemented")}</span>
                  </div>
                )}

                <div className="grid grid-cols-1 md:grid-cols-2 gap-3">
                  <label className="flex flex-col gap-1">
                    <span className="flex items-center gap-1.5 text-ink-muted">
                      <Mic size={13} aria-hidden="true" />
                      <span>{t("room.step1Title")}</span>
                    </span>
                    <select
                      className="aq-select w-full"
                      value={room.selectedMicId}
                      onChange={(e) => selectRoomMic(e.target.value)}
                      data-testid="room-mic-select"
                    >
                      <option value="default">{t("rw.micDefault")}</option>
                      {room.inputs.map((dev) => (
                        <option key={dev.id} value={dev.id}>
                          {dev.name}
                        </option>
                      ))}
                      {micUnavailable && (
                        <option value={room.selectedMicId}>
                          {room.selectedMicId} ({t("rw.micUnavailableTag")})
                        </option>
                      )}
                    </select>
                  </label>

                  <label className="flex flex-col gap-1">
                    <span className="text-ink-muted">{t("rw.channelLabel")}</span>
                    <select
                      className="aq-select w-full"
                      value={room.channel}
                      onChange={(e) => setRoomChannel(e.target.value as RoomChannel)}
                      data-testid="room-channel-select"
                    >
                      <option value="both">{t("rw.chBoth")}</option>
                      <option value="left">{t("rw.chLeft")}</option>
                      <option value="right">{t("rw.chRight")}</option>
                    </select>
                  </label>
                </div>

                {micUnavailable && (
                  <div className="flex items-center gap-2 p-2.5 rounded-sm border border-warn/60 bg-warn/15 text-ink">
                    <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
                    <span>{t("rw.micUnavailableWarn", { name: room.selectedMicId })}</span>
                  </div>
                )}

                {/* Kalibrációs fájl (.cal/.txt/.frd/.csv) */}
                <div className="rounded-sm border border-border bg-surface-0 p-3 flex flex-col gap-2">
                  <div className="flex flex-wrap items-center justify-between gap-2">
                    <span className="font-medium text-ink">{calSummary}</span>
                    <div className="flex items-center gap-1.5">
                      <input
                        ref={calInputRef}
                        type="file"
                        accept=".cal,.txt,.frd,.csv"
                        className="hidden"
                        onChange={(e) => void handleCalFile(e.target.files?.[0] ?? null)}
                      />
                      <button
                        type="button"
                        className="aq-btn h-[28px] text-[11px]"
                        onClick={() => calInputRef.current?.click()}
                        data-testid="btn-room-load-cal"
                      >
                        <Upload size={12} aria-hidden="true" />
                        <span>{t("imp.browse")}</span>
                      </button>
                      {room.cal && (
                        <button
                          type="button"
                          className="aq-btn aq-btn-ghost h-[28px] text-[11px]"
                          onClick={() => setRoomCal(null, null)}
                          data-testid="btn-room-clear-cal"
                        >
                          <Trash2 size={12} aria-hidden="true" />
                          <span>{t("lib.clear")}</span>
                        </button>
                      )}
                    </div>
                  </div>
                  {room.calError && (
                    <div className="text-danger text-[11px]" role="alert">
                      {room.calError}
                    </div>
                  )}
                </div>

                {/* Korábbi mérés betöltése (.json) */}
                <div className="flex items-center justify-between gap-2 pt-2 border-t border-border">
                  <span className="text-ink-muted">{t("room.helpMic")}</span>
                  <div>
                    <input
                      ref={sessionInputRef}
                      type="file"
                      accept=".json"
                      className="hidden"
                      onChange={(e) => void handleLoadSessionFile(e.target.files?.[0] ?? null)}
                    />
                    <button
                      type="button"
                      className="aq-btn h-[28px] text-[11px] shrink-0"
                      onClick={() => sessionInputRef.current?.click()}
                      data-testid="btn-room-load-session"
                    >
                      <Upload size={12} aria-hidden="true" />
                      <span>{t("rw.loadSession")}</span>
                    </button>
                  </div>
                </div>
              </div>
            )}

            {/* === 2. LÉPÉS: Szintellenőrzés (F-064) === */}
            {room.step === 2 && (
              <div className="flex flex-col gap-3" data-testid="room-step-2">
                <div className="rounded-sm border border-border bg-surface-0 p-3.5 flex flex-col gap-3">
                  <div className="flex flex-wrap items-center justify-between gap-2">
                    <div className="flex items-center gap-2">
                      <Volume2 size={15} className="text-accent" aria-hidden="true" />
                      <span className="font-medium text-ink">{t("room.step2Title")}</span>
                    </div>
                    <button
                      type="button"
                      className={`aq-btn h-[30px] text-[12px] ${room.levelCheckRunning ? "aq-btn-danger-led" : "aq-btn-primary"}`}
                      disabled={!connected}
                      onClick={() => (room.levelCheckRunning ? stopLevelCheck() : startLevelCheck())}
                      data-testid="btn-room-level-check"
                    >
                      {room.levelCheckRunning ? (
                        <Square size={12} aria-hidden="true" />
                      ) : (
                        <Play size={12} aria-hidden="true" />
                      )}
                      <span>
                        {room.levelCheckRunning ? t("rw.levelStop") : t("rw.levelStart")}
                      </span>
                    </button>
                  </div>

                  {/* Mérési hangerő csúszka (-40..-6 dBFS, alap -20) */}
                  <label className="flex flex-col gap-1">
                    <div className="flex items-center justify-between">
                      <span className="text-ink-muted">{t("rw.levelVolumeLabel")}</span>
                      <span
                        className="font-mono text-ink tabular-nums"
                        data-testid="room-level-slider-val"
                      >
                        {room.levelDb} dBFS
                      </span>
                    </div>
                    <input
                      type="range"
                      className="aq-range"
                      min={-40}
                      max={-6}
                      step={1}
                      value={room.levelDb}
                      onChange={(e) => setRoomLevelDb(Number(e.target.value))}
                      data-testid="room-level-slider"
                    />
                  </label>

                  {/* Valós idejű szintjelző (-60..0 dBFS, R2 scaleX + R15 ikon+szöveg) */}
                  <div className="flex flex-col gap-1.5">
                    <div className="aq-meter-track h-3">
                      <div
                        className="aq-meter-fill"
                        style={{
                          transform: `scaleX(${levelNorm})`,
                          backgroundColor:
                            levelZone === "high"
                              ? "var(--danger)"
                              : levelZone === "ok"
                                ? "var(--ok)"
                                : "var(--warn)",
                        }}
                      />
                    </div>
                    <div className="flex items-center justify-between text-[11px] tabular-nums">
                      <span className="flex items-center gap-1.5 text-ink">
                        {levelZone === "ok" && (
                          <CheckCircle2 size={13} className="text-ok" aria-hidden="true" />
                        )}
                        {(levelZone === "low" || levelZone === "high") && (
                          <AlertTriangle
                            size={13}
                            className={levelZone === "high" ? "text-danger" : "text-warn"}
                            aria-hidden="true"
                          />
                        )}
                        <span>
                          {levelZone === "low"
                            ? t("rw.levelLow")
                            : levelZone === "ok"
                              ? t("rw.levelOk")
                              : levelZone === "high"
                                ? t("rw.levelHigh")
                                : t("rw.levelIdlePrompt")}
                        </span>
                      </span>
                      <span className="font-mono text-ink-muted">
                        {levelValDb !== null ? `${levelValDb.toFixed(1)} dBFS` : "— dBFS"}
                      </span>
                    </div>
                  </div>

                  {room.micAgcWarning && (
                    <div
                      className="flex items-center gap-2 p-2.5 rounded-sm border border-warn/60 bg-warn/15 text-ink"
                      role="alert"
                    >
                      <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
                      <span>{t("rw.agcWarning")}</span>
                    </div>
                  )}
                </div>

                {measureErrText && (
                  <div
                    className="flex items-center gap-2 p-2.5 rounded-sm border border-danger/60 bg-danger/15 text-ink"
                    role="alert"
                  >
                    <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
                    <span>{measureErrText}</span>
                  </div>
                )}
              </div>
            )}

            {/* === 3. LÉPÉS: Mérés és többpontos felvétel (F-065) === */}
            {room.step === 3 && (
              <div className="flex flex-col gap-3" data-testid="room-step-3">
                <div className="flex flex-wrap items-center justify-between gap-2 px-3 py-2 rounded-sm border border-border bg-surface-0 text-[11px]">
                  <span className="text-ink-muted">{calSummary}</span>
                  <span className="font-mono text-ink tabular-nums">
                    {t("rw.pointCount", { n: room.pointCount })}
                  </span>
                </div>

                {room.appendNextPoint && (
                  <div className="px-3 py-2 rounded-sm border border-accent/50 bg-accent/12 text-ink">
                    {t("rw.moveMicPrompt", { n: room.pointCount + 1 })}
                  </div>
                )}

                <div className="rounded-sm border border-border bg-surface-0 p-3.5 flex flex-col gap-3">
                  <div className="flex flex-wrap items-center gap-2">
                    <button
                      type="button"
                      className="aq-btn aq-btn-primary h-[32px] text-[12px]"
                      disabled={!connected || room.sweepRunning}
                      onClick={startMeasurement}
                      data-testid="btn-room-start-sweep"
                    >
                      <Play size={13} aria-hidden="true" />
                      <span>{t("rw.startSweep")}</span>
                    </button>
                    <button
                      type="button"
                      className="aq-btn aq-btn-danger-led h-[32px] text-[12px]"
                      disabled={!room.sweepRunning}
                      onClick={stopMeasurement}
                      data-testid="btn-room-emergency-stop"
                    >
                      <Square size={12} aria-hidden="true" />
                      <span>{t("rw.emergencyStop")}</span>
                    </button>
                  </div>

                  {/* R0: „Zengés” mód – hosszabb mérőjel és lecsengés a terem utózengéséhez */}
                  <label className="flex items-start gap-2 text-[11px] cursor-pointer">
                    <input
                      type="checkbox"
                      className="mt-0.5"
                      checked={room.reverbMode}
                      disabled={room.sweepRunning}
                      onChange={(e) => setRoomReverbMode(e.target.checked)}
                      data-testid="chk-room-reverb-mode"
                    />
                    <span>
                      <span className="text-ink">{t("room.ir.reverbMode")}</span>
                      <span className="block text-ink-muted">{t("room.ir.reverbModeHint")}</span>
                    </span>
                  </label>

                  {/* Folyamatjelző (R2 scaleX, R8 tabular-nums) */}
                  <div className="flex flex-col gap-1">
                    <div className="aq-meter-track h-2.5">
                      <div
                        className="aq-meter-fill"
                        style={{
                          transform: `scaleX(${room.sweepProgress})`,
                          backgroundColor: "var(--accent)",
                        }}
                      />
                    </div>
                    <div className="flex justify-between font-mono text-[11px] text-ink-muted tabular-nums">
                      <span>{room.sweepRunning ? room.sweepStepId || "sweep" : t("tools.stateStandby")}</span>
                      <span>{Math.round(room.sweepProgress * 100)}%</span>
                    </div>
                  </div>
                </div>

                {measureErrText && (
                  <div
                    className="flex items-center gap-2 p-2.5 rounded-sm border border-danger/60 bg-danger/15 text-ink"
                    role="alert"
                  >
                    <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
                    <span>{measureErrText}</span>
                  </div>
                )}

                {/* Mérési pontok listája */}
                {room.points.length > 0 && (
                  <div className="rounded-sm border border-border bg-surface-0 overflow-hidden">
                    {room.points.map((pt, idx) => (
                      <div
                        key={pt.id}
                        className="flex items-center justify-between gap-2 px-3 py-1.5 border-b border-border last:border-b-0 font-mono text-[11px] tabular-nums"
                      >
                        <span>
                          #{idx + 1} · SNR {pt.snr_db.toFixed(1)} dB · Peak {pt.peak_db.toFixed(1)} dBFS
                        </span>
                        <button
                          type="button"
                          className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                          onClick={() => setDeletePointId(pt.id)}
                          aria-label={t("lib.delete")}
                        >
                          <Trash2 size={12} aria-hidden="true" />
                        </button>
                      </div>
                    ))}
                  </div>
                )}
              </div>
            )}

            {/* === 4. LÉPÉS: Eredmény és finomhangolás (F-066) === */}
            {room.step === 4 && room.result && (
              <div className="flex flex-col gap-3" data-testid="room-step-4">
                {/* Közérthető kiértékelés */}
                <div className="rounded-sm border border-border bg-surface-0 p-2.5 text-[12px] text-ink">
                  <div>
                    {lang === "hu"
                      ? room.result.human_summary_hu || room.result.human_summary_en
                      : room.result.human_summary_en || room.result.human_summary_hu}
                  </div>
                  <div className="font-mono text-[10px] text-ink-subtle mt-1 flex flex-wrap gap-3 tabular-nums">
                    <span>SNR: {room.result.snr_db.toFixed(1)} dB</span>
                    <span>
                      {room.result.cal_file
                        ? t("rw.resultCalUsed", { file: room.result.cal_file })
                        : t("rw.resultCalNone")}
                    </span>
                    <span>{t("rw.pointCount", { n: room.pointCount })}</span>
                  </div>
                </div>

                {/* Korrekció módja + többpontos mérés gomb */}
                <div className="flex flex-wrap items-center justify-between gap-2">
                  {hasSplitOption && (
                    <div className="flex items-center gap-1.5">
                      <span className="text-ink-muted">{t("rw.modeLabel")}</span>
                      <div className="aq-seg">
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
                        className="aq-btn aq-btn-ghost h-6 w-6 p-0"
                        onClick={() => setModeHelpOpen((v) => !v)}
                        aria-label={t("rw.modeHelpBtn")}
                        title={t("rw.modeHelpBtn")}
                      >
                        <HelpCircle size={13} aria-hidden="true" />
                      </button>
                    </div>
                  )}

                  <button
                    type="button"
                    className="aq-btn h-[26px] text-[11px]"
                    onClick={prepareNextPoint}
                    data-testid="btn-room-next-point"
                  >
                    <span>{t("rw.nextPointBtn")}</span>
                  </button>
                </div>

                {modeHelpOpen && (
                  <div className="p-2.5 rounded-sm border border-border bg-surface-0 text-[11px] text-ink-muted">
                    {t("rw.modeHelpText")}
                  </div>
                )}

                {typeof room.result.lr_level_diff_db === "number" &&
                  Math.abs(room.result.lr_level_diff_db) > 1.0 && (
                    <div className="px-2.5 py-1.5 rounded-sm border border-border bg-surface-0 text-[11px] text-ink-muted">
                      {room.result.lr_level_diff_db > 0
                        ? t("rw.lrDiffRight", { db: Math.abs(room.result.lr_level_diff_db).toFixed(1) })
                        : t("rw.lrDiffLeft", { db: Math.abs(room.result.lr_level_diff_db).toFixed(1) })}
                    </div>
                  )}

                {/* 2D görbe-előnézet (kizárólag motor-adatból) */}
                <RoomCurveCanvas result={room.result} eqMode={room.eqMode} />

                {/* Jelmagyarázat */}
                <div className="flex flex-wrap items-center gap-3 text-[10px] font-mono text-ink-muted">
                  {hasSplitOption && room.eqMode === "split" ? (
                    <>
                      <span style={{ color: "#7aa7d9" }}>{t("rw.legendMeasuredL")}</span>
                      <span style={{ color: "#f0a368" }}>{t("rw.legendMeasuredR")}</span>
                      <span style={{ color: "#00aaff" }}>--- {t("rw.legendTarget")}</span>
                      <span style={{ color: "#00ff88" }}>{t("rw.legendCorrectedL")}</span>
                      <span style={{ color: "#ffbe3b" }}>{t("rw.legendCorrectedR")}</span>
                    </>
                  ) : (
                    <>
                      <span style={{ color: "#888899" }}>● {t("rw.legendMeasured")}</span>
                      <span style={{ color: "#00aaff" }}>--- {t("rw.legendTarget")}</span>
                      <span style={{ color: "#00ff88" }}>● {t("rw.legendCorrected")}</span>
                    </>
                  )}
                </div>

                {/* R0: a mért impulzusválaszok (pontonként, csatornánként) */}
                <RoomIrPanel />

                {/* R1: szobaakusztikai elemzések a megtartott IR-ből */}
                <RoomAnalysisPanel />

                {/* 3 fő csúszka: Mélyek, Magasak, Headroom */}
                <div className="grid grid-cols-1 sm:grid-cols-3 gap-3">
                  <label className="flex flex-col gap-1">
                    <div className="flex justify-between">
                      <span className="text-ink-muted">{t("rw.bass")}</span>
                      <span className="font-mono tabular-nums">
                        {room.bassDb > 0 ? `+${room.bassDb.toFixed(1)}` : room.bassDb.toFixed(1)} dB
                      </span>
                    </div>
                    <input
                      type="range"
                      className="aq-range"
                      min={-6}
                      max={10}
                      step={0.5}
                      value={room.bassDb}
                      onChange={(e) => updateRoomTune({ bassDb: Number(e.target.value) }, true)}
                      data-testid="room-bass-slider"
                    />
                  </label>

                  <label className="flex flex-col gap-1">
                    <div className="flex justify-between">
                      <span className="text-ink-muted">{t("rw.treble")}</span>
                      <span className="font-mono tabular-nums">
                        {room.trebleDb > 0 ? `+${room.trebleDb.toFixed(1)}` : room.trebleDb.toFixed(1)} dB
                      </span>
                    </div>
                    <input
                      type="range"
                      className="aq-range"
                      min={-6}
                      max={3}
                      step={0.5}
                      value={room.trebleDb}
                      onChange={(e) => updateRoomTune({ trebleDb: Number(e.target.value) }, true)}
                      data-testid="room-treble-slider"
                    />
                  </label>

                  <label className="flex flex-col gap-1">
                    <div className="flex justify-between">
                      <span className="text-ink-muted">{t("rw.headroom")}</span>
                      <span className="font-mono tabular-nums">{room.headroomDb.toFixed(1)} dB</span>
                    </div>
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
                  </label>
                </div>

                {/* Haladó beállítások */}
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
                    <div className="flex flex-col gap-3 mt-2 p-3 rounded-sm border border-border bg-surface-0">
                      <div className="grid grid-cols-1 sm:grid-cols-3 gap-3">
                        <label className="flex flex-col gap-1">
                          <span className="text-ink-muted">{t("rw.targetModelLabel")}</span>
                          <select
                            className="aq-select w-full"
                            value={room.target}
                            onChange={(e) =>
                              setRoomTargetPreset(e.target.value as RoomTargetModel)
                            }
                            data-testid="room-target-select"
                          >
                            <option value="room_balanced">{t("rw.targetBalanced")}</option>
                            <option value="room_warm">{t("rw.targetWarm")}</option>
                            <option value="flat">{t("rw.targetFlat")}</option>
                          </select>
                        </label>

                        <label className="flex flex-col gap-1">
                          <span className="text-ink-muted">{t("rw.smoothingLabel")}</span>
                          <select
                            className="aq-select w-full"
                            value={String(room.smoothing)}
                            onChange={(e) => {
                              const raw = e.target.value;
                              const val: RoomSmoothing =
                                raw === "var" ? "var" : (Number(raw) as 1 | 3 | 6 | 12);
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
                          <div className="flex justify-between">
                            <span className="text-ink-muted">{t("rw.kneeLabel")}</span>
                            <span className="font-mono tabular-nums">{room.kneeHz} Hz</span>
                          </div>
                          <input
                            type="range"
                            className="aq-range"
                            min={60}
                            max={250}
                            step={10}
                            value={room.kneeHz}
                            onChange={(e) =>
                              updateRoomTune({ kneeHz: Number(e.target.value) }, true)
                            }
                            data-testid="room-knee-slider"
                          />
                        </label>
                      </div>

                      <div className="flex items-center justify-between gap-2">
                        <span className="font-mono text-[10px] text-ink-subtle">
                          {t("imp.bands", {
                            n:
                              hasSplitOption && room.eqMode === "split"
                                ? (room.result.bands_left?.length ?? 0) +
                                  (room.result.bands_right?.length ?? 0)
                                : room.result.bands.length,
                          })}
                        </span>
                        <button
                          type="button"
                          className="aq-btn h-[26px] text-[11px]"
                          onClick={handleSaveSessionFile}
                        >
                          <Download size={12} aria-hidden="true" />
                          <span>{t("rw.saveSession")}</span>
                        </button>
                      </div>

                      {/* Szűrőlista */}
                      <pre className="m-0 p-2 rounded-sm border border-border bg-surface-1 font-mono text-[10px] max-h-[110px] overflow-auto">
                        {hasSplitOption && room.eqMode === "split"
                          ? [
                              t("rw.filterListLeft"),
                              ...(room.result.bands_left ?? []).map(
                                (b, i) =>
                                  `  ${i + 1}. ${b.freq.toFixed(1)} Hz  ${b.gainDb >= 0 ? "+" : ""}${b.gainDb.toFixed(1)} dB  Q=${b.q.toFixed(2)}`
                              ),
                              t("rw.filterListRight"),
                              ...(room.result.bands_right ?? []).map(
                                (b, i) =>
                                  `  ${i + 1}. ${b.freq.toFixed(1)} Hz  ${b.gainDb >= 0 ? "+" : ""}${b.gainDb.toFixed(1)} dB  Q=${b.q.toFixed(2)}`
                              ),
                            ].join("\n")
                          : (room.result.bands ?? [])
                              .map(
                                (b, i) =>
                                  `${i + 1}. ${b.freq.toFixed(1)} Hz  ${b.gainDb >= 0 ? "+" : ""}${b.gainDb.toFixed(1)} dB  Q=${b.q.toFixed(2)}`
                              )
                              .join("\n") || t("rw.filterListNone")}
                      </pre>
                    </div>
                  )}
                </div>
              </div>
            )}

            {/* === 5. LÉPÉS: Alkalmazás, A/B, visszavonás, mentés profilként (F-067) === */}
            {room.step === 5 && room.result && (
              <div className="flex flex-col gap-3" data-testid="room-step-5">
                <p className="m-0 text-ink-muted">{t("rw.applyHelp")}</p>

                <div className="flex flex-wrap items-center gap-2">
                  <button
                    type="button"
                    className="aq-btn aq-btn-primary h-[32px] text-[12px]"
                    onClick={() => applyRoomCorrection(computedPreampDb)}
                    data-testid="btn-room-apply"
                  >
                    <CheckCircle2 size={13} aria-hidden="true" />
                    <span>{t("room.applyBtn")}</span>
                  </button>

                  <button
                    type="button"
                    className={`aq-btn h-[32px] text-[12px] ${room.abOriginal ? "aq-btn-active" : ""}`}
                    disabled={!room.applied}
                    onClick={toggleRoomAbCompare}
                    aria-pressed={room.abOriginal}
                    data-testid="btn-room-ab"
                  >
                    <span>
                      {t("room.abBtn")}: {room.abOriginal ? t("ab.original") : t("ab.processed")}
                    </span>
                  </button>

                  <button
                    type="button"
                    className="aq-btn h-[32px] text-[12px]"
                    disabled={!room.preApplySnapshot}
                    onClick={undoRoomCorrection}
                    data-testid="btn-room-undo"
                  >
                    <RotateCcw size={13} aria-hidden="true" />
                    <span>{t("room.undoBtn")}</span>
                  </button>

                  <button
                    type="button"
                    className="aq-btn h-[32px] text-[12px]"
                    disabled={!room.applied}
                    onClick={() => setSaveProfileOpen(true)}
                    data-testid="btn-room-save-profile"
                  >
                    <Save size={13} aria-hidden="true" />
                    <span>{t("room.saveProfileBtn")}</span>
                  </button>
                </div>

                {room.applied && (
                  <div className="rounded-sm border border-ok/60 bg-ok/15 p-3 text-ink flex flex-col gap-1">
                    <div>
                      {(room.appliedPreampDb ?? 0) === 0
                        ? t("rw.appliedCutOnly")
                        : t("rw.appliedWithPreamp", {
                            preamp: (room.appliedPreampDb ?? 0).toFixed(1),
                          })}
                    </div>
                    {Math.abs(abMidbandDelta) >= 1.0 && (
                      <div className="text-[11px] text-ink-muted">
                        {abMidbandDelta < 0
                          ? t("rw.abQuieterNotice", { db: Math.abs(abMidbandDelta).toFixed(1) })
                          : t("rw.abLouderNotice", { db: Math.abs(abMidbandDelta).toFixed(1) })}
                      </div>
                    )}
                  </div>
                )}
              </div>
            )}
          </div>

          {/* Lábléc: Vissza / Tovább / Bezárás */}
          <div className="flex items-center justify-between gap-2 pt-2.5 border-t border-border shrink-0">
            <button
              type="button"
              className="aq-btn h-[30px] text-[12px]"
              disabled={room.step <= 1}
              onClick={() => setRoomStep((room.step - 1) as 1 | 2 | 3 | 4 | 5)}
              data-testid="btn-room-prev"
            >
              <ArrowLeft size={13} className="rtl:rotate-180" aria-hidden="true" />
              <span>{t("rw.navBack")}</span>
            </button>

            <div className="flex items-center gap-2 aq-actions">
              <button type="button" className="aq-btn h-[30px] text-[12px]" onClick={handleClose}>
                {t("common.close")}
              </button>
              {room.step < 5 && (
                <button
                  type="button"
                  className="aq-btn aq-btn-primary h-[30px] text-[12px]"
                  disabled={!canGoNext}
                  onClick={() => setRoomStep((room.step + 1) as 1 | 2 | 3 | 4 | 5)}
                  data-testid="btn-room-next"
                >
                  <span>{t("rw.navNext")}</span>
                  <ArrowRight size={13} className="rtl:rotate-180" aria-hidden="true" />
                </button>
              )}
            </div>
          </div>
        </Dialog.Popup>
      </Dialog.Portal>

      {/* R12: Mérési pont törlése megerősítéssel */}
      <ConfirmDialog
        open={deletePointId !== null}
        onOpenChange={(o) => !o && setDeletePointId(null)}
        title={t("lib.delete")}
        description={`#${deletePointId ?? ""}`}
        confirmLabel={t("lib.delete")}
        danger
        onConfirm={() => {
          if (deletePointId !== null) deleteMeasurementPoint(deletePointId);
        }}
      />

      {/* R12: Mentés profilként (PromptDialog, nulla window.prompt) */}
      <PromptDialog
        open={saveProfileOpen}
        onOpenChange={setSaveProfileOpen}
        title={t("room.saveProfileBtn")}
        initialValue={t("rw.defaultProfileName")}
        confirmLabel={t("lib.save")}
        onSubmit={(name) => {
          const saved = saveCurrentRoomAsProfile(name);
          showToast(t("lib.saved", { name: saved }), "ok");
        }}
      />
    </Dialog.Root>
  );
}
