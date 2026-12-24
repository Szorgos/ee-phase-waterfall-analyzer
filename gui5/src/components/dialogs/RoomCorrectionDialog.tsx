import { useEffect, useRef, useState } from "react";
import { Dialog } from "@base-ui/react/dialog";
import {
  Activity,
  AlertTriangle,
  ArrowLeft,
  ArrowRight,
  BarChart3,
  CheckCircle2,
  HelpCircle,
  Mic,
  Play,
  Plus,
  RefreshCw,
  Square,
  Trash2,
  Upload,
  Volume2,
  X,
} from "lucide-react";
import { translate, type LangCode } from "@/i18n";
import { ageDays, calDiffers, measuredSpan, micDiffers, phoneNoticeKey, resolvedMicId } from "@/dsp/storedMeasurement";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { hasMicCalStore, useMicStore } from "@/store/micStore";
import { useSystemStore } from "@/store/systemStore";
import {
  calFieldsForMeasurement,
  hasRoomVerifyCap,
  ROOM_SWEEP_SECS,
  roomSweepExtraSec,
  roomSweepSec,
  useToolsStore,
  type RoomChannel,
  type RoomEqMode,
} from "@/store/toolsStore";
import { ConfirmDialog } from "@/components/ConfirmDialog";
import { SegmentedControl } from "@/components/ui/SegmentedControl";
import { HelpLink } from "@/help/HelpLink";
import { MicCalPanel } from "@/components/dialogs/MicCalPanel";
import { RemoteMicList, micDisplayName, remoteMicResultText } from "@/components/dialogs/RemoteMicList";
import { HumResultInfo, micRawText } from "@/components/dialogs/MicHumInfo";
import { isRemoteInput, isVerifiedPath, localInputs, micKeyForInput, missingMicName, pathOf } from "@/utils/remoteMic";
import { ensureImportParserLoaded } from "@/utils/sharedScripts";
import { openMeasureView } from "@/views/measure/navigation";
import { sendEngineMessage } from "@/ws/session";
import type { MeasurementResultMessage } from "@/ws/protocol";

const STEPS = [
  { id: 1 as const, key: "room.step1Title" },
  { id: 2 as const, key: "room.step2Title" },
  { id: 3 as const, key: "meas.step3Title" },
];

const ERROR_KEY_MAP: Record<string, string> = {
  NOT_IMPLEMENTED: "rw.notImplemented",
  BUSY: "rw.errBusy",
  UNAUTHORIZED: "rw.errAuth",
  NO_INPUT_DEVICE: "rw.errNoMic",
  MIC_no_device: "rw.errNoMic",
  MIC_busy: "rw.errMicBusy",
  MIC_permission: "rw.errMicPermission",
  MIC_format: "rw.errMicFormat",
  MIC_timeout: "rw.errMicTimeout",
  MIC_backend: "rw.errMicBackend",
  MIC_TOO_QUIET: "rw.levelLow",
  MIC_CLIPPING: "rw.levelHigh",
  NOISY_ROOM: "rw.errNoisy",
  NO_SIGNAL: "rw.errNoSignal",
  PLAYBACK_FAILED: "rw.errPlayback",
  INVALID_CAL: "mcal.errInvalidCal",
  // K2: telefonos mikrofon (ws-protokoll.md 8.6)
  MIC_PATH_UNVERIFIED: "rmic.err.MIC_PATH_UNVERIFIED",
  MIC_CLOCK_DRIFT: "rmic.err.MIC_CLOCK_DRIFT",
  MIC_PILOT_MISSING: "rmic.err.MIC_PILOT_MISSING",
  MIC_RESAMPLE: "rmic.err.MIC_RESAMPLE",
  MIC_DIGITAL_SILENCE: "rmic.err.MIC_DIGITAL_SILENCE",
  MIC_not_armed: "rmic.err.MIC_not_armed",
  MIC_platform: "rmic.err.MIC_platform",
  MIC_gone: "rmic.err.MIC_gone",
  MIC_overrun: "rmic.err.MIC_overrun",
  MIC_too_large: "rmic.err.MIC_too_large",
  MIC_invalid: "rmic.err.MIC_invalid",
  MIC_cancelled: "rmic.err.MIC_cancelled",
  MIC_STOPPED: "rmic.err.MIC_STOPPED",
  // U3b: ellenőrző mérés
  NO_POINTS: "verify.errNoPoints",
  VERIFY_UNSUPPORTED: "verify.errUnsupported",
};

/**
 * U3 (D5): gyenge jelnél javasolt mérési szint: a mostani szint + a lánc negatív előerősítésének nagysága, legfeljebb
 * −6 dBFS (a szintcsúszka felső határa), egész dB-re.
 */
export function verifyRaisedLevelDb(levelDb: number, preampDb: number | undefined): number {
  const pre = typeof preampDb === "number" && Number.isFinite(preampDb) ? preampDb : 0;
  return Math.min(-6, Math.round(levelDb + Math.abs(Math.min(0, pre))));
}

/**
 * A szobamérés hibakódjának lefordított szövege; ismeretlen vagy hiányzó kulcsnál
 * általános hibaszöveg a kóddal (`rw.errGeneric`), nem a nyers fordítási kulcs.
 */
export function roomMeasureErrorText(lang: LangCode, code: string, detail?: string | null): string {
  const key = ERROR_KEY_MAP[code];
  if (key) {
    const translated = translate(lang, key);
    // K2: a telefon saját oka (a motor hibaszövegében) szó szerint, a telefon nyelvén kerül a mondat végére
    if (translated !== key) {
      return code === "MIC_platform" && detail
        ? `${translated} ${translate(lang, "rmic.err.platformDetail", { detail })}`
        : translated;
    }
  }
  const genericKey = "rw.errGeneric";
  const generic = translate(lang, genericKey, { code });
  return generic !== genericKey ? generic : code;
}

/**
 * J2: a mikrofon indításának hibája (nem a szintjéé). Ilyenkor a felület a frissített listából választást kér; másik
 * mikrofonra magától nem vált, mert egy csendben kiválasztott másik bemenettel (pl. webkamera) hamis lenne a mérés.
 */
export function isMicStartError(code: string | null | undefined): boolean {
  return Boolean(code && code.startsWith("MIC_") && code !== "MIC_TOO_QUIET" && code !== "MIC_CLIPPING");
}

/** A „Lista frissítése” gomb ennyi idő után akkor is újra használható, ha a motor nem válaszolt. */
export const MIC_REFRESH_TIMEOUT_MS = 5000;

/**
 * Új mérés: 3 lépéses dialógus (F3; korábban 5 lépés, F-063 – F-067). Mikrofon és kalibráció, hangszint, mérés.
 * Az eredmény, az elemzések és a szobakorrekció az Eszközök › Mérés nézetbe költöztek; a dialógus a mérés végén a
 * „Kész” sorral és az „Eredmény megnézése” gombbal zárul.
 * - A lépésjelző nem fül, hanem haladásjelző: csak a már bejárt lépések kattinthatók.
 * - A mérést kizárólag a motor végzi (`measurement_*` üzenetek); a kalibráció mikrofononként megmarad (F-063).
 * - R2 (`scaleX`), R8 (`tabular-nums`), R11 (Base UI Dialog), R15 (ikon+szöveg).
 */
export function RoomCorrectionDialog() {
  const lang = useAppStore((s) => s.lang);
  const connected = useAppStore((s) => s.connectionPhase === "connected");

  const activeModal = useSystemStore((s) => s.activeModal);
  const closeModal = useSystemStore((s) => s.closeModal);
  const showToast = useSystemStore((s) => s.showToast);

  // K2: kalibrációtár és telefonos mikrofon (a motor képességei szerint)
  const calStore = useDspStore((s) => hasMicCalStore(s.caps));
  const micNames = useMicStore((s) => s.names);
  const micBindings = useMicStore((s) => s.bindings);
  const micItems = useMicStore((s) => s.items);
  const pathTestRunning = useMicStore((s) => s.pathTest !== null);

  const room = useToolsStore((s) => s.room);
  const setRoomStep = useToolsStore((s) => s.setRoomStep);
  const selectRoomMic = useToolsStore((s) => s.selectRoomMic);
  const setRoomChannel = useToolsStore((s) => s.setRoomChannel);
  const setRoomCal = useToolsStore((s) => s.setRoomCal);
  const setRoomLevelDb = useToolsStore((s) => s.setRoomLevelDb);
  const startLevelCheck = useToolsStore((s) => s.startLevelCheck);
  const stopLevelCheck = useToolsStore((s) => s.stopLevelCheck);
  const setRemoveHum = useToolsStore((s) => s.setRemoveHum);
  const startMeasurement = useToolsStore((s) => s.startMeasurement);
  const stopMeasurement = useToolsStore((s) => s.stopMeasurement);
  const prepareNextPoint = useToolsStore((s) => s.prepareNextPoint);
  const setRoomAppend = useToolsStore((s) => s.setRoomAppend);
  const loadSavedMeasurement = useToolsStore((s) => s.loadSavedMeasurement);
  const setRoomReverbMode = useToolsStore((s) => s.setRoomReverbMode);
  const setRoomSweepSec = useToolsStore((s) => s.setRoomSweepSec);
  // U3b: ellenőrző mód
  const verifyCap = useDspStore((s) => hasRoomVerifyCap(s.caps));
  const setRoomVerifyMode = useToolsStore((s) => s.setRoomVerifyMode);
  const prepareNextVerifyPoint = useToolsStore((s) => s.prepareNextVerifyPoint);
  const deleteMeasurementPoint = useToolsStore((s) => s.deleteMeasurementPoint);
  // Vészleállítás ellenőrző mérés közben: a „nem került be új pont” sor (új indításig)
  const [verifyStopped, setVerifyStopped] = useState(false);

  const [helpOpen, setHelpOpen] = useState(false);
  const [confirmClose, setConfirmClose] = useState(false);
  const [visited, setVisited] = useState(1);
  const calInputRef = useRef<HTMLInputElement | null>(null);
  const sessionInputRef = useRef<HTMLInputElement | null>(null);
  // J2 utókör (helyi felületi állapot, WS-változás nélkül):
  // - micListRefreshing: a „Lista frissítése” kérés válaszára vár (a következő `audio_devices`, legfeljebb 5 s);
  // - micErrorSuperseded: a mikrofonhiba után a felhasználó másik mikrofont választott, ezért a régi hibaszöveg
  //   már félrevezető lenne; a választó és az újraindítás útja megmarad. Új hiba (vagy új indítás) alaphelyzetbe állítja.
  const [micListRefreshing, setMicListRefreshing] = useState(false);
  const [micErrorSuperseded, setMicErrorSuperseded] = useState(false);
  // Szinkron zár a frissítőgombra: az állapot csak a következő renderben látszik, ezért gyors egymás utáni
  // kattintások (vagy programozott `click()`-ek) mind átjutnának rajta. A zárat a válasz vagy az 5 s-os tartalék oldja.
  // Ugyanez a zár jelzi azt is, hogy a következő lista a felhasználó által kért frissítés válasza.
  const micRefreshLockRef = useRef(false);

  const open = activeModal === "roomCorrection";
  const t = (key: string, vars?: Record<string, string | number>) => translate(lang, key, vars);

  // A frissítés véget ér, ha megjön a lista (az `audio_devices` mindig új tömböt ad), vagy 5 s után (nem ragad be).
  // Csak a kézi frissítés válasza rejtheti el a „nincs ilyen mikrofon” szöveget, ha a kiválasztott mikrofon
  // visszajött; a hiba után magától küldött listakérés válasza nem (a szöveg akkor még a friss hibáról szól).
  useEffect(() => {
    if (micRefreshLockRef.current) {
      micRefreshLockRef.current = false;
      const selected = room.selectedMicId;
      const back =
        selected === "default" ? room.inputs.length > 0 : room.inputs.some((d) => d.id === selected);
      if (room.measureError === "MIC_no_device" && back) setMicErrorSuperseded(true);
    }
    setMicListRefreshing(false);
    // A lista megérkezése a kiváltó esemény; a hibakód és a kiválasztás itt csak olvasott érték.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [room.inputs]);
  useEffect(() => {
    if (!micListRefreshing) return;
    const timer = window.setTimeout(() => {
      micRefreshLockRef.current = false;
      setMicListRefreshing(false);
    }, MIC_REFRESH_TIMEOUT_MS);
    return () => window.clearTimeout(timer);
  }, [micListRefreshing]);
  useEffect(() => {
    setMicErrorSuperseded(false);
  }, [room.measureError]);

  const refreshMicList = () => {
    if (micRefreshLockRef.current) return;
    micRefreshLockRef.current = true;
    setMicListRefreshing(true);
    sendEngineMessage({ type: "list_audio_devices" });
  };

  // Közös import_parser előtöltése kalibrációs fájlhoz; megnyitáskor a bejárt lépések a jelenlegiig
  useEffect(() => {
    if (open) {
      void ensureImportParserLoaded();
      setVisited(useToolsStore.getState().room.step);
    }
  }, [open]);
  useEffect(() => {
    setVisited((v) => Math.max(v, room.step));
  }, [room.step]);

  const closeNow = () => {
    if (room.levelCheckRunning) stopLevelCheck();
    if (room.sweepRunning) stopMeasurement();
    setRemoveHum(false);   // S3 (D6 = A): a brummkivonás kapcsolója csak a mérési ablak bezárásáig él
    setConfirmClose(false);
    closeModal();
  };

  // F4: mérés közben a bezárás leállítaná a mérést, ezért előbb megerősítést kér (R12); a „Mégse” a mérést tovább futtatja.
  const handleClose = () => {
    if (room.sweepRunning) {
      setConfirmClose(true);
      return;
    }
    closeNow();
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
        /** U3d: a mentéskori korrekciós simítás (felület-szintű mező; régebbi fájlban nincs) */
        correction_smoothing?: unknown;
        /** A mentéskor kikapcsolt szűrők (felület-szintű mező; régebbi fájlban nincs) */
        filters_off?: unknown;
      };
      if (!Array.isArray(raw.freqs) || !Array.isArray(raw.measured_dbs)) {
        showToast(t("rw.invalidSession"), "error");
        return;
      }
      loadSavedMeasurement(raw, raw.eq_mode, raw.correction_smoothing, raw.filters_off);
      // F3: a betöltött mérés a Mérés nézet Frekvenciamenet nézetében látszik (a korrekció ott állítható)
      closeModal();
      openMeasureView("response", undefined, "result");
    } catch {
      showToast(t("rw.invalidSession"), "error");
    }
  };

  const viewResult = () => {
    const done = room.measureDone;
    closeModal();
    openMeasureView("response", done?.pointId, "result");
  };

  const micUnavailable =
    room.selectedMicId !== "default" &&
    room.inputs.length > 0 &&
    !room.inputs.some((d) => d.id === room.selectedMicId);
  // K12: az eltűnt mikrofon neve; az azonosítója (Windowson hosszú kódsor) sehol nem jelenik meg
  const missingName = missingMicName(room.selectedMicId, room.micLastSeen, micNames, lang);
  const missingLabel = missingName ?? t("rw.micPrevious");

  // K2: telefonos mikrofon – mérni csak igazolt úton lehet; a szintpróba igazolás nélkül is fut
  const selectedDev = room.inputs.find((d) => d.id === room.selectedMicId) ?? null;
  const selectedRemote = room.selectedMicId.startsWith("remote:");
  const remoteNeedsTest = selectedRemote && !(selectedDev && isVerifiedPath(selectedDev));

  const levelValDb = room.micHoldDb ?? room.micPeakDb;
  const levelNorm = levelValDb !== null ? Math.max(0, Math.min(1, (levelValDb + 60) / 60)) : 0;
  const levelZone: "idle" | "low" | "ok" | "high" =
    levelValDb === null ? "idle" : levelValDb < -40 ? "low" : levelValDb <= -6 ? "ok" : "high";

  // A kalibráció összegzése: tárbeli kötés (K2), ennek híján a böngészőben tárolt (régi) kalibráció
  const boundCal = calStore ? (micItems.find((i) => i.id === micBindings[micKeyForInput(room.selectedMicId || "default")]) ?? null) : null;
  const calAngle = boundCal
    ? boundCal.angle === 0 || boundCal.angle === 90
      ? boundCal.angle
      : null
    : (room.cal?.parsed.calAngle ?? room.cal?.parsed.angle ?? null);
  const calFileName = boundCal?.file_name ?? room.cal?.fileName ?? null;
  const calSummary = calFileName
    ? calAngle !== null
      ? t("rw.step3CalFileAngle", { file: calFileName, angle: calAngle })
      : t("rw.step3CalFile", { file: calFileName })
    : t("rw.step3CalNone");

  // J2 utókör: másik mikrofon választása után a régi mikrofonhiba szövege eltűnik (a választó marad)
  const measureErrText =
    room.measureError && !(micErrorSuperseded && isMicStartError(room.measureError))
      ? roomMeasureErrorText(lang, room.measureError, room.measureErrorMessage)
      : null;

  // A motor lépésazonosítója belső név: a felület a jelentését írja ki (lejátszás vagy feldolgozás)
  const progressText = room.sweepRunning
    ? room.sweepStepId === "mic_start"
      ? t("meas.progress.micStarting")
      : room.sweepStepId === "sweep_playback"
        ? t("meas.progress.playing")
        : t("meas.progress.analyzing")
    : t("tools.stateStandby");

  // J2: mikrofonhibánál a hibadoboz alatt a (frissített) mikrofonlista, választáskéréssel
  const micRetry = isMicStartError(room.measureError) ? (
    <div className="flex flex-wrap items-center gap-2 text-ink" data-testid="room-mic-retry">
      <label htmlFor="room-mic-retry-select">{t("rw.micChooseAfterError")}</label>
      <select
        id="room-mic-retry-select"
        className="aq-select min-w-[200px] flex-1"
        value={room.selectedMicId}
        onChange={(e) => {
          selectRoomMic(e.target.value);
          setMicErrorSuperseded(true);
        }}
        data-testid="room-mic-retry-select"
      >
        <option value="default">{t("rw.micDefault")}</option>
        {room.inputs.map((dev) => (
          <option
            key={dev.id}
            value={dev.id}
            disabled={isRemoteInput(dev) && pathOf(dev) === "blocked"}
          >
            {micDisplayName(dev, micNames, lang)}
          </option>
        ))}
        {micUnavailable && (
          <option value={room.selectedMicId}>
            {missingLabel} ({t("rw.micUnavailableTag")})
          </option>
        )}
      </select>
      <button
        type="button"
        className="aq-btn h-[28px] text-[11px] shrink-0"
        onClick={refreshMicList}
        disabled={micListRefreshing}
        aria-busy={micListRefreshing}
        data-testid="room-mic-retry-refresh"
      >
        <RefreshCw size={12} aria-hidden="true" className={micListRefreshing ? "motion-safe:animate-spin" : ""} />
        <span>{micListRefreshing ? t("rw.micRefreshing") : t("rw.micRefresh")}</span>
      </button>
    </div>
  ) : null;

  // U3b: ellenőrző mód (a 3. lépésben; a mérőgomb `verify: true`-t küld)
  const verifyMode = room.verifyMode;
  const res = room.result;
  const rawCount = room.pointCount;
  const verifyCount = res?.verify_point_count ?? 0;
  // A következő ellenőrző hely sorszáma: az első pont új kört kezd, a továbbiak a körhöz adódnak
  const nextVerifyNo = room.appendNextPoint ? verifyCount + 1 : 1;
  // Más mikrofon vagy kalibráció, mint a nyers mérésnél (a tároló a nyers mérés indításakor jegyzi meg)
  const curCalKey = calFieldsForMeasurement(room).cal_id ?? room.cal?.fileName ?? null;
  const rawMic = room.rawMeasureMic;
  // N8: elsősorban a motor pontonkénti adata dönt (újraindítás után is); ahol az nem tudja, az ablak memóriája
  const pointMicDiffers = micDiffers(room.points, resolvedMicId(room.selectedMicId, room.inputs));
  const pointCal = calDiffers(room.points, calFieldsForMeasurement(room));
  const micMismatch =
    verifyMode &&
    ((pointMicDiffers ?? (rawMic !== null && rawMic.micId !== (room.selectedMicId || "default"))) ||
      (pointCal?.differs ?? (rawMic !== null && rawMic.calKey !== curCalKey)));
  // N8: a meglévő pontokhoz hozzáadás előtti figyelmeztetések (terv 5.)
  const appendWarnings: Array<{ id: string; text: string }> = [];
  if (!verifyMode && room.points.length > 0) {
    if (res?.algo_old) appendWarnings.push({ id: "algo", text: t("meas.stored.warnAlgo") });
    if (pointMicDiffers) appendWarnings.push({ id: "mic", text: t("meas.append.warnMic") });
    if (pointCal?.differs) {
      const file = micItems.find((i) => i.id === pointCal.calId)?.file_name;
      appendWarnings.push({
        id: "cal",
        text: file ? t("meas.append.warnCalFile", { file }) : t("meas.append.warnCal"),
      });
    }
    const span = measuredSpan(room.points);
    const days = span ? ageDays(span.first, Date.now()) : 0;
    if (days >= 1) appendWarnings.push({ id: "days", text: t("meas.append.warnDays", { n: days }) });
  }
  const vdone = verifyMode && room.verifyDone && !room.sweepRunning ? room.verifyDone : null;
  const lowSnr = vdone !== null && res?.verify_low_snr === true;
  const raisedLevel = verifyRaisedLevelDb(room.levelDb, res?.verify_preamp_db);
  const micName = selectedDev
    ? micDisplayName(selectedDev, micNames, lang)
    : room.selectedMicId === "default"
      ? t("rw.micDefault")
      : micUnavailable
        ? `${missingLabel} (${t("rw.micUnavailableTag")})`
        : missingLabel;

  const startSweep = () => {
    setVerifyStopped(false);
    startMeasurement(verifyMode ? { verify: true } : undefined);
  };
  const emergencyStop = () => {
    if (room.verifyRunning) setVerifyStopped(true);
    stopMeasurement();
  };
  // D5: újramérés magasabb szinttel, kézi indítással. Az első helynél az új kör a pontot cseréli; a későbbi helynél
  // a gyenge pont törlődik, és az új pont a körhöz adódik.
  const retryVerifyLouder = () => {
    if (!vdone) return;
    setRoomLevelDb(raisedLevel);
    if (vdone.no > 1) {
      deleteMeasurementPoint(vdone.pointId);
      prepareNextVerifyPoint();
    } else {
      setRoomVerifyMode(true);
    }
  };
  // NO_POINTS: nincs nyers pont a motorban → nyers mérés (új sorozat)
  const startRawInstead = () => {
    setRoomVerifyMode(false);
    setRoomAppend(false);
    setVerifyStopped(false);
    startMeasurement();
  };
  const viewVerifyResult = () => {
    closeModal();
    openMeasureView("response", undefined, "result");
  };

  const done = !verifyMode && room.measureDone && !room.sweepRunning ? room.measureDone : null;
  const remoteInfo = (done || vdone) && room.result ? remoteMicResultText(t, room.result) : null;
  // S3: a szintpróba mikrofonjának nyers módja; az eredménynél a legutóbbi mérésé (ha a motor küldte)
  const micRawLine = micRawText(t, room.micRaw, room.micFx);
  const resultRawLine = (done || vdone) && room.result ? micRawText(t, room.result.mic_raw, room.result.mic_fx) : null;
  const humInfo =
    (done || vdone) && room.result ? (
      <HumResultInfo
        t={t}
        result={room.result}
        removeHum={room.removeHum}
        disabled={room.sweepRunning}
        onToggle={setRemoveHum}
      />
    ) : null;
  const hasPoints = room.points.length > 0;
  const phoneKey = (done || vdone) && room.result ? phoneNoticeKey(room.result) : null;
  const phoneLow = phoneKey ? t(phoneKey) : null;

  return (
    <>
    <Dialog.Root open={open} onOpenChange={(o) => !o && handleClose()}>
      <Dialog.Portal>
        <Dialog.Backdrop className="aq-dialog-backdrop" />
        {/* K12: rögzített magasság – a középre igazított ablak nem nő az üzenetekkel, így a gombok nem mozdulnak el
            (a lépés tartalma belül görgethető) */}
        <Dialog.Popup
          className="aq-dialog-popup aq-dialog-popup-wide flex flex-col h-[min(640px,88vh)]"
          data-testid="dialog-room-correction"
        >
          {/* Fejléc */}
          <div className="flex items-center justify-between gap-2 pb-2.5 border-b border-border shrink-0">
            <div className="flex items-center gap-2 min-w-0">
              <Activity size={16} className="text-accent shrink-0" aria-hidden="true" />
              <Dialog.Title className="m-0 text-[15px] font-semibold text-ink truncate" data-testid="room-dialog-title">
                {verifyMode ? t("verify.dialogTitle") : t("meas.dialogTitle")}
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

          {/* 3 lépéses haladásjelző (nem fül): a bejárt lépések kattinthatók, a későbbiek az okot mondják */}
          <nav className="py-2.5 border-b border-border shrink-0" aria-label={t("meas.stepsLabel")}>
            <ol className="m-0 p-0 list-none grid grid-cols-3 gap-1.5">
              {STEPS.map((st) => {
                const active = room.step === st.id;
                const locked = st.id > visited || room.sweepRunning;
                return (
                  <li key={st.id} className="min-w-0">
                    <button
                      type="button"
                      disabled={locked && !active}
                      aria-current={active ? "step" : undefined}
                      title={locked && !active ? t("meas.stepLocked") : undefined}
                      onClick={() => !active && setRoomStep(st.id)}
                      className={`w-full flex items-center gap-1.5 px-2 py-1.5 rounded-sm border text-[11px] text-start transition-colors cursor-pointer disabled:opacity-45 disabled:cursor-not-allowed ${
                        active
                          ? "border-accent bg-accent/15 text-ink font-semibold"
                          : "border-border bg-surface-0 text-ink-muted hover:bg-surface-2"
                      }`}
                      data-testid={`room-step-pill-${st.id}`}
                    >
                      <span className="truncate">{t(st.key)}</span>
                    </button>
                  </li>
                );
              })}
            </ol>
          </nav>

          {/* Önállóan görgethető lépéstartalom (1366×768-on nem lóg ki) */}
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
                      {localInputs(room.inputs).map((dev) => (
                        <option key={dev.id} value={dev.id}>
                          {micDisplayName(dev, micNames, lang)}
                        </option>
                      ))}
                      {selectedRemote && selectedDev && (
                        <option value={room.selectedMicId}>{t("rmic.pcSelectRemote")}</option>
                      )}
                      {micUnavailable && (
                        <option value={room.selectedMicId}>
                          {missingLabel} ({t("rw.micUnavailableTag")})
                        </option>
                      )}
                    </select>
                  </label>

                  {verifyMode ? (
                    // U3b: ellenőrző módban a csatorna a nyers mérésé (különben a motor channel_mismatch-et adna)
                    <div className="flex flex-col gap-1" data-testid="room-channel-fixed">
                      <span className="text-ink-muted">{t("rw.channelLabel")}</span>
                      <span className="text-ink">
                        {t("verify.channelFixed", {
                          ch: t(room.channel === "left" ? "rw.chLeft" : room.channel === "right" ? "rw.chRight" : "rw.chBoth"),
                        })}
                      </span>
                    </div>
                  ) : (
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
                  )}
                </div>

                {micUnavailable && (
                  <div className="flex items-center gap-2 p-2.5 rounded-sm border border-warn/60 bg-warn/15 text-ink">
                    <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
                    <span>
                      {missingName
                        ? t("rw.micUnavailableWarn", { name: missingName })
                        : t("rw.micUnavailableWarnUnnamed")}
                    </span>
                  </div>
                )}

                <HelpLink topic="tool.microphone" textKey="help.micLink" />

                {/* K2: telefonos mérőmikrofonok (caps „remote_mic” vagy telefonos bemenet az eszközlistában) */}
                <RemoteMicList />

                {/* K2: kalibráció a motor tárában (caps „mic_cal_store”), mikrofononként; régi motornál a mostani út */}
                {calStore && <MicCalPanel />}

                {/* Kalibrációs fájl (.cal/.txt/.frd/.csv): régi motor, a kalibráció a böngészőben */}
                {!calStore && (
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
                )}

                {/* Korábbi mérés betöltése (.json): a Mérés nézetben nyílik meg */}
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
                      className={`aq-btn h-[30px] text-[12px] ${room.levelCheckRunning ? "aq-btn-danger-led" : ""}`}
                      disabled={!connected || (pathTestRunning && !room.levelCheckRunning)}
                      onClick={() => (room.levelCheckRunning ? stopLevelCheck() : startLevelCheck())}
                      data-testid="btn-room-level-check"
                    >
                      {room.levelCheckRunning ? <Square size={12} aria-hidden="true" /> : <Play size={12} aria-hidden="true" />}
                      <span>{room.levelCheckRunning ? t("rw.levelStop") : t("rw.levelStart")}</span>
                    </button>
                  </div>

                  {/* Mérési hangerő csúszka (-40..-6 dBFS, alap -20) */}
                  <label className="flex flex-col gap-1">
                    <div className="flex items-center justify-between">
                      <span className="text-ink-muted">{t("rw.levelVolumeLabel")}</span>
                      <span className="font-mono text-ink tabular-nums" data-testid="room-level-slider-val">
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
                            levelZone === "high" ? "var(--danger)" : levelZone === "ok" ? "var(--ok)" : "var(--warn)",
                        }}
                      />
                    </div>
                    <div className="flex items-center justify-between text-[11px] tabular-nums">
                      <span className="flex items-center gap-1.5 text-ink">
                        {levelZone === "ok" && <CheckCircle2 size={13} className="text-ok" aria-hidden="true" />}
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

                  {selectedRemote && room.remoteLevel && (
                    <div className="text-[11px] text-ink-muted" data-testid="room-level-remote">
                      {t("rmic.levelRemote")}
                    </div>
                  )}

                  {micRawLine && (
                    <div
                      className={`text-[11px] ${room.micFx === "on" ? "text-ink" : "text-ink-muted"}`}
                      data-testid="room-level-mic-raw"
                    >
                      {micRawLine}
                    </div>
                  )}

                  {room.micAgcWarning && (
                    <div className="flex items-center gap-2 p-2.5 rounded-sm border border-warn/60 bg-warn/15 text-ink" role="alert">
                      <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
                      <span>{t("rw.agcWarning")}</span>
                    </div>
                  )}
                </div>

                {measureErrText && (
                  <div className="flex items-center gap-2 p-2.5 rounded-sm border border-danger/60 bg-danger/15 text-ink" role="alert">
                    <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
                    <span>{measureErrText}</span>
                  </div>
                )}
                {micRetry}
              </div>
            )}

            {/* === 3. LÉPÉS: Mérés (F-065); a végén „Kész” és „Eredmény megnézése” === */}
            {room.step === 3 && (
              <div className="flex flex-col gap-3" data-testid="room-step-3">
                {verifyMode && (
                  <p className="m-0 text-[11px] text-ink-muted" data-testid="room-verify-intro">
                    {t("verify.intro")}
                  </p>
                )}
                <div className="flex flex-wrap items-center gap-2 px-3 py-2 rounded-sm border border-border bg-surface-0 text-[11px]">
                  <span className="text-ink-muted" data-testid="room-step3-summary">
                    {verifyMode
                      ? t("verify.summary", { mic: micName, cal: calSummary, level: room.levelDb })
                      : t("meas.step3Summary", { mic: micName, cal: calSummary })}
                  </span>
                  <button
                    type="button"
                    className="aq-btn"
                    disabled={room.sweepRunning}
                    onClick={() => setRoomStep(1)}
                    aria-label={t("meas.changeMicAria")}
                    data-testid="btn-room-change-mic"
                  >
                    {t("meas.changeMic")}
                  </button>
                  <span className="font-mono text-ink tabular-nums ms-auto">{t("rw.pointCount", { n: room.pointCount })}</span>
                </div>

                {micMismatch && (
                  <div
                    className="flex items-center gap-2 p-2.5 rounded-sm border border-warn/60 bg-warn/15 text-ink text-[11px]"
                    role="status"
                    data-testid="room-verify-mic-mismatch"
                  >
                    <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
                    <span>{t("verify.micMismatch")}</span>
                  </div>
                )}

                {vdone ? (
                  <div
                    className="rounded-sm border border-ok/60 bg-ok/15 p-3.5 flex flex-col gap-3"
                    role="status"
                    data-testid="room-verify-done"
                  >
                    <span className="flex items-center gap-2 text-ink">
                      <CheckCircle2 size={15} className="text-ok shrink-0" aria-hidden="true" />
                      <span>
                        {t("verify.doneLine", { no: vdone.no, n: rawCount, snr: vdone.snr.toFixed(1) })}
                      </span>
                    </span>
                    {remoteInfo && (
                      <span className="text-[11px] text-ink-muted" data-testid="room-done-remote">
                        {remoteInfo}
                      </span>
                    )}
                    {resultRawLine && (
                      <span className="text-[11px] text-ink-muted" data-testid="room-done-mic-raw">
                        {resultRawLine}
                      </span>
                    )}
                    {phoneLow && (
                      <span className="text-[11px] text-ink-muted" data-testid="room-done-phone-low">
                        {phoneLow}
                      </span>
                    )}
                    {humInfo}
                    {lowSnr && (
                      <div
                        className="flex flex-col gap-2 p-2.5 rounded-sm border border-warn/60 bg-warn/15 text-ink text-[11px]"
                        data-testid="room-verify-low-snr"
                      >
                        <span className="flex items-center gap-2">
                          <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
                          <span>
                            {t("verify.lowSnr", {
                              pre: (res?.verify_preamp_db ?? 0).toFixed(1),
                              drop: (res?.verify_snr_drop_db ?? 0).toFixed(1),
                            })}
                          </span>
                        </span>
                        {raisedLevel > room.levelDb && (
                          <button
                            type="button"
                            className="aq-btn self-start"
                            onClick={retryVerifyLouder}
                            data-testid="btn-room-verify-louder"
                          >
                            <RefreshCw size={12} aria-hidden="true" />
                            <span>{t("verify.retryLouder", { level: raisedLevel })}</span>
                          </button>
                        )}
                      </div>
                    )}
                    <div className="flex flex-wrap items-center gap-2">
                      <button
                        type="button"
                        className="aq-btn h-[32px]"
                        onClick={prepareNextVerifyPoint}
                        data-testid="btn-room-verify-next"
                      >
                        <Plus size={13} aria-hidden="true" />
                        <span>{t("verify.nextPlace")}</span>
                      </button>
                      <button
                        type="button"
                        className="aq-btn aq-btn-primary h-[32px]"
                        onClick={viewVerifyResult}
                        data-testid="btn-room-verify-view"
                      >
                        <BarChart3 size={13} aria-hidden="true" />
                        <span>{t("verify.viewResult")}</span>
                      </button>
                    </div>
                  </div>
                ) : done ? (
                  <div
                    className="rounded-sm border border-ok/60 bg-ok/15 p-3.5 flex flex-col gap-3"
                    role="status"
                    data-testid="room-measure-done"
                  >
                    <span className="flex items-center gap-2 text-ink">
                      <CheckCircle2 size={15} className="text-ok shrink-0" aria-hidden="true" />
                      <span>{t("meas.doneLine", { no: done.no, snr: done.snr.toFixed(1) })}</span>
                    </span>
                    {remoteInfo && (
                      <span className="text-[11px] text-ink-muted" data-testid="room-done-remote">
                        {remoteInfo}
                      </span>
                    )}
                    {resultRawLine && (
                      <span className="text-[11px] text-ink-muted" data-testid="room-done-mic-raw">
                        {resultRawLine}
                      </span>
                    )}
                    {phoneLow && (
                      <span className="text-[11px] text-ink-muted" data-testid="room-done-phone-low">
                        {phoneLow}
                      </span>
                    )}
                    {humInfo}
                    <div className="flex flex-wrap items-center gap-2">
                      <button
                        type="button"
                        className="aq-btn h-[32px] text-[12px]"
                        onClick={prepareNextPoint}
                        data-testid="btn-room-another"
                      >
                        <Plus size={13} aria-hidden="true" />
                        <span>{t("meas.another")}</span>
                      </button>
                      <button
                        type="button"
                        className="aq-btn aq-btn-primary h-[32px] text-[12px]"
                        onClick={viewResult}
                        data-testid="btn-room-view-result"
                      >
                        <BarChart3 size={13} aria-hidden="true" />
                        <span>{t("meas.viewResult")}</span>
                      </button>
                    </div>
                  </div>
                ) : (
                  <>
                    {hasPoints && !room.sweepRunning && !(verifyMode && room.appendNextPoint) && (
                      <fieldset className="m-0 p-0 border-0 flex flex-col gap-1.5" data-testid="room-append-choice">
                        <legend className="p-0 mb-1 text-ink-muted">{t("meas.appendLegend")}</legend>
                        <label className="flex items-start gap-2 cursor-pointer">
                          <input
                            type="radio"
                            name="room-append"
                            className="mt-0.5"
                            checked={!verifyMode && room.appendNextPoint}
                            onChange={() => {
                              setRoomVerifyMode(false);
                              setRoomAppend(true);
                            }}
                            data-testid="room-append-yes"
                          />
                          <span className="text-ink">{t("meas.appendYes", { n: room.pointCount })}</span>
                        </label>
                        {appendWarnings.length > 0 && (
                          <div
                            className="flex flex-col gap-1 p-2.5 rounded-sm border border-warn/60 bg-warn/15 text-ink text-[11px]"
                            role="status"
                            data-testid="room-append-warnings"
                          >
                            {appendWarnings.map((w) => (
                              <span key={w.id} className="flex items-start gap-2" data-testid={`room-append-warn-${w.id}`}>
                                <AlertTriangle size={12} className="text-warn shrink-0 mt-0.5" aria-hidden="true" />
                                <span>{w.text}</span>
                              </span>
                            ))}
                          </div>
                        )}
                        <label className="flex items-start gap-2 cursor-pointer">
                          <input
                            type="radio"
                            name="room-append"
                            className="mt-0.5"
                            checked={!verifyMode && !room.appendNextPoint}
                            onChange={() => {
                              setRoomVerifyMode(false);
                              setRoomAppend(false);
                            }}
                            data-testid="room-append-no"
                          />
                          <span>
                            <span className="text-ink">{t("meas.appendNo", { n: room.pointCount })}</span>
                            <span className="block text-[11px] text-ink-muted" data-testid="room-append-no-hint">
                              {t("meas.appendNoHint")}
                              {verifyCount > 0 && ` ${t("verify.newSeriesHint")}`}
                            </span>
                          </span>
                        </label>
                        {/* U3b: harmadik lehetőség, csak ha a motor ismeri az ellenőrző mérést (room_verify) */}
                        {verifyCap && (
                          <label className="flex items-start gap-2 cursor-pointer">
                            <input
                              type="radio"
                              name="room-append"
                              className="mt-0.5"
                              checked={verifyMode}
                              onChange={() => setRoomVerifyMode(true)}
                              data-testid="room-append-verify"
                            />
                            <span>
                              <span className="text-ink">{t("verify.choice")}</span>
                              <span className="block text-[11px] text-ink-muted">{t("verify.choiceHint")}</span>
                            </span>
                          </label>
                        )}
                      </fieldset>
                    )}

                    {verifyMode ? (
                      <div
                        className="px-3 py-2 rounded-sm border border-accent/50 bg-accent/12 text-ink"
                        data-testid="room-verify-place"
                      >
                        {nextVerifyNo <= rawCount
                          ? t("verify.placePrompt", { no: nextVerifyNo, n: rawCount })
                          : t("verify.placePromptExtra", { no: nextVerifyNo, n: rawCount })}
                      </div>
                    ) : (
                      room.appendNextPoint && (
                        <div className="px-3 py-2 rounded-sm border border-accent/50 bg-accent/12 text-ink">
                          {t("rw.moveMicPrompt", { n: room.pointCount + 1 })}
                        </div>
                      )
                    )}

                    <div className="rounded-sm border border-border bg-surface-0 p-3.5 flex flex-col gap-3">
                      {(remoteNeedsTest || pathTestRunning) && (
                        <div className="flex items-center gap-2 p-2.5 rounded-sm border border-warn/60 bg-warn/15 text-ink text-[11px]" role="status" data-testid="room-remote-needtest">
                          <AlertTriangle size={14} className="text-warn shrink-0" aria-hidden="true" />
                          <span>{pathTestRunning ? t("rmic.testBusy") : t("rmic.needTest")}</span>
                        </div>
                      )}
                      <div className="flex flex-wrap items-center gap-2">
                        <button
                          type="button"
                          className="aq-btn aq-btn-primary h-[32px] text-[12px]"
                          disabled={
                            !connected ||
                            room.sweepRunning ||
                            remoteNeedsTest ||
                            pathTestRunning ||
                            (verifyMode && !verifyCap)
                          }
                          onClick={startSweep}
                          data-testid="btn-room-start-sweep"
                        >
                          <Play size={13} aria-hidden="true" />
                          <span>{verifyMode ? t("verify.startSweep") : t("rw.startSweep")}</span>
                        </button>
                        <button
                          type="button"
                          className="aq-btn aq-btn-danger-led h-[32px] text-[12px]"
                          disabled={!room.sweepRunning}
                          onClick={emergencyStop}
                          data-testid="btn-room-emergency-stop"
                        >
                          <Square size={12} aria-hidden="true" />
                          <span>{t("rw.emergencyStop")}</span>
                        </button>
                      </div>

                      {/* A mérőjel hossza. A feliratok számai a motor kiértékelésével, szintetikus szobán mért értékek */}
                      <div className="flex flex-col gap-1.5 text-[11px]">
                        <div className="flex flex-wrap items-center gap-x-3 gap-y-1.5">
                          <span className="text-ink">{t("room.sweepLen")}</span>
                          <SegmentedControl
                            testId="room-sweep-len"
                            ariaLabel={t("room.sweepLen")}
                            options={ROOM_SWEEP_SECS.map((sec) => ({
                              value: String(sec),
                              label: t("room.sweepLen.opt", { sec }),
                              testId: `room-sweep-len-${sec}`,
                            }))}
                            value={String(room.sweepSec)}
                            disabled={room.sweepRunning}
                            onChange={(v) => {
                              const sec = ROOM_SWEEP_SECS.find((s) => String(s) === v);
                              if (sec) setRoomSweepSec(sec);
                            }}
                          />
                        </div>
                        <span className="text-ink-muted" data-testid="room-sweep-len-hint">
                          {roomSweepSec(room) !== room.sweepSec
                            ? t("room.sweepLen.reverb", { sec: roomSweepSec(room) })
                            : room.sweepSec === ROOM_SWEEP_SECS[0]
                              ? t("room.sweepLen.hint3")
                              : [
                                  t("room.sweepLen.longer", { sec: roomSweepExtraSec(room) }),
                                  t(room.sweepSec === 6 ? "room.sweepLen.hint6" : "room.sweepLen.hint12"),
                                  t("room.sweepLen.limits"),
                                ].join(" ")}
                        </span>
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
                            style={{ transform: `scaleX(${room.sweepProgress})`, backgroundColor: "var(--accent)" }}
                          />
                        </div>
                        <div
                          className="flex justify-between text-[11px] text-ink-muted tabular-nums"
                          role="status"
                          aria-live="polite"
                          data-testid="room-sweep-status"
                        >
                          <span>{progressText}</span>
                          <span className="font-mono">{Math.round(room.sweepProgress * 100)}%</span>
                        </div>
                      </div>
                    </div>
                  </>
                )}

                {verifyStopped && !room.sweepRunning && !room.measureError && (
                  <div className="text-[11px] text-ink-muted" role="status" data-testid="room-verify-stopped">
                    {t("verify.stopped")}
                  </div>
                )}
                {measureErrText && (
                  <div className="flex items-center gap-2 p-2.5 rounded-sm border border-danger/60 bg-danger/15 text-ink" role="alert">
                    <AlertTriangle size={14} className="text-danger shrink-0" aria-hidden="true" />
                    <span data-testid="room-measure-error">{measureErrText}</span>
                  </div>
                )}
                {/* U3b: nincs nyers pont a motorban → nyers mérés indítása (új sorozat) */}
                {verifyMode && room.measureError === "NO_POINTS" && !room.sweepRunning && (
                  <button
                    type="button"
                    className="aq-btn h-[30px] self-start"
                    disabled={!connected || remoteNeedsTest || pathTestRunning}
                    onClick={startRawInstead}
                    data-testid="btn-room-verify-start-raw"
                  >
                    <Play size={13} aria-hidden="true" />
                    <span>{t("verify.startRaw")}</span>
                  </button>
                )}
                {micRetry}
              </div>
            )}
          </div>

          {/* Lábléc: Vissza / Bezárás / Tovább (a 3. lépésen a mérés gombjai az elsődlegesek) */}
          <div className="flex items-center justify-between gap-2 pt-2.5 border-t border-border shrink-0">
            <button
              type="button"
              className="aq-btn h-[30px] text-[12px]"
              disabled={room.step <= 1 || room.sweepRunning}
              onClick={() => setRoomStep((room.step - 1) as 1 | 2 | 3)}
              data-testid="btn-room-prev"
            >
              <ArrowLeft size={13} className="rtl:rotate-180" aria-hidden="true" />
              <span>{t("rw.navBack")}</span>
            </button>

            <div className="flex items-center gap-2 aq-actions">
              <button type="button" className="aq-btn h-[30px] text-[12px]" onClick={handleClose}>
                {t("common.close")}
              </button>
              {room.step < 3 && (
                <button
                  type="button"
                  className="aq-btn aq-btn-primary h-[30px] text-[12px]"
                  onClick={() => setRoomStep((room.step + 1) as 1 | 2 | 3)}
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
    </Dialog.Root>
      <ConfirmDialog
        open={confirmClose && room.sweepRunning}
        onOpenChange={setConfirmClose}
        title={t("meas.closeBusyTitle")}
        description={t("meas.closeBusyText")}
        confirmLabel={t("meas.closeBusyConfirm")}
        danger={false}
        onConfirm={closeNow}
      />
    </>
  );
}
