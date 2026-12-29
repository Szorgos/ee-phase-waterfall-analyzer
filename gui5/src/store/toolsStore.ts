import { create } from "zustand";
import {
  BURN_IN_MODULES,
  BURN_IN_SAVED_KEY,
  BURN_IN_WORKLET_SOURCE,
} from "@/dsp/burnInEngine";
import { translate } from "@/i18n";
import { withoutBidiMarks } from "@/i18n/bidi";
import { useAppStore } from "@/store/appStore";
import { useDspStore, withoutChainAutosave } from "@/store/dspStore";
import { delaysWithoutAlign, useLrAlignStore } from "@/store/lrAlignStore";
import { registerProfileRenameHook } from "@/store/profileRenameHooks";
import { hasMicCalStore, useMicStore } from "@/store/micStore";
import { useSystemStore } from "@/store/systemStore";
import {
  findInput,
  isRemoteInput,
  isSelectable,
  lastSeenMic,
  micKeyForInput,
  recommendedRemote,
  REMOTE_PREFIX,
  type LastSeenMic,
} from "@/utils/remoteMic";
import type { SharedMicCalResult } from "@/utils/sharedScripts";
import { pointLr } from "@/dsp/lrAlign";
import { csdRequest, spectrogramRequest } from "@/dsp/noiseRing";
import { analysisKey, isPhaseKind, type AnalysisOptions, type RoomAnalysisEntry } from "@/dsp/roomAnalysis";
import {
  EXCESS_COMMON_CAP,
  EXCESS_CONST,
  excessCommonKey,
  excessCommonRequest,
  normPointIds,
  type ExcessCommonEntry,
  type ExcessCommonRequestOutcome,
} from "@/dsp/excessCommon";
import { deviceProfileKeys } from "@/utils/sinkUtils";
import type {
  AnalysisBands,
  AnalysisExcessCommonResult,
  AnalysisKind,
  MeasurementIrVariant,
  AnalysisResultMessage,
  SinkInfo,
  AudioDevicesMessage,
  AudioInputDeviceInfo,
  AutoProfileConfig,
  AutoProfileConfigMessage,
  AutoProfileSwitchedMessage,
  DspModuleId,
  EqBandPayload,
  IrStoredMessage,
  MeasurementErrorMessage,
  MeasurementIrChannel,
  MeasurementIrSavedMessage,
  MeasurementPointSummary,
  MeasurementResponseMessage,
  MeasurementPointsUpdatedMessage,
  MeasurementProgressMessage,
  LrPolarityLevel,
  MeasurementResultMessage,
  MeasurementSaveState,
  MicFxState,
  MicLevelMessage,
  MicRawState,
  RefineBand,
  ServerMessage,
} from "@/ws/protocol";
import {
  activeRoomResult,
  carryRoomBandOff,
  computeRefinePreampDb,
  measurementBandToEqPayload,
  ownEqBands,
  parseRoomBandOff,
  refineBandToEqPayload,
  ROOM_BANDS_ALL_ON,
  roomAnyOff,
  roomFilterCounts,
  type RoomBandOff,
} from "@/dsp/roomMath";
import {
  newSeriesAdvised,
  phoneNoticeKey,
  resultMeasuredAt,
  seriesUsesPhoneMic,
  withoutPhoneCorrection,
} from "@/dsp/storedMeasurement";
import { clearRoomFilters, loadRoomFilters, pointsFromMeasurement, saveRoomFilters } from "@/store/roomFiltersPersist";
import {
  deleteIrIfUnused,
  NEUTRAL_CONVOLVER,
  switchConvolver,
  takeConvolver,
  type ConvolverSnapshot,
} from "@/store/roomConvolver";
import { setNativeKeepAwake } from "@/ws/nativeBridge";
import { registerRoomMeasurementReader } from "@/dsp/eqTargetOverlay";
import { sendEngineMessage } from "@/ws/session";
import { encodeFloatWav, parseAeirFrame } from "@/dsp/irBinary";
import { triggerTextDownload } from "@/dsp/presets";
import {
  buildResponseText,
  measExportStem,
  measIrKey,
  parseMeasIrTag,
  triggerBinaryDownload,
} from "@/dsp/roomIrExport";

const STORAGE_AUTO_PROFILE = "aq_auto_profile_cfg";
const STORAGE_MIC_CAL_PREFIX = "aq_mic_cal_";

/** Az automatikus profil ablakából mentve: a „Mentve” üzenet a motor válaszára (auto_profile_config) jelenik meg. */
let autoProfileSavePending = false;

export interface StoredMicCalibration {
  fileName: string;
  parsed: SharedMicCalResult;
}

/** `room_preserve`: a motor a célt a mért görbe széles menetéből készíti (`include/room/preserve_target.hpp`). */
export type RoomTargetModel = "room_balanced" | "room_warm" | "flat" | "room_preserve";
export type RoomSmoothing = "var" | 1 | 3 | 6 | 12;
export type RoomChannel = "both" | "left" | "right";
export type RoomEqMode = "split" | "common";

export interface RoomPreApplySnapshot {
  bands: EqBandPayload[];
  bandsR: EqBandPayload[];
  eqSplit: boolean;
  preamp: number;
  eqOn: boolean;
  /** A limiter az alkalmazás előtt, és hogy az alkalmazás kapcsolta-e be (csak akkor állítjuk vissza). */
  limiterOn: boolean;
  limiterAutoOn: boolean;
  /** Az `apply_measurement` a késleltetést és a polaritást is átírja (`ws_bridge.hpp`, handleApplyMeasurement). */
  delayL: number;
  delayR: number;
  invertL: boolean;
  invertR: boolean;
  /** A Convolver az alkalmazás előtt (beállítás, szűrő, be volt-e kapcsolva); régebbi mentésben nincs. */
  conv?: ConvolverSnapshot;
}

/** Részletes korrekció: a Convolverbe töltött, tárba mentett szűrőfájl. */
export interface AppliedDetailed {
  id: string;
  name: string;
  sr: number;
  frames: number;
  gainCostDb: number;
}

/**
 * U3 (D4): egy alkalmazott finomító kör visszavonási pontja: a lánc a kör alkalmazása előtt, és hogy az melyik kör
 * volt (1 = az első korrekció). A „Visszavonás” körönként lép vissza.
 */
export interface RoomRefineUndoEntry {
  snapshot: RoomPreApplySnapshot;
  round: number;
  /** A kör előtt alkalmazott korrekció sávjai (`RoomCorrectionState.appliedBands`). */
  appliedBands?: EqBandPayload[] | null;
}

/** U3: a motor ezt a képességet adja (`state.caps`), ha ismeri az ellenőrző mérést (`start_measurement` `verify`). */
export const ROOM_VERIFY_CAP = "room_verify";

/**
 * U3 (G8): régebbi motor a `verify` mezőt nem ismeri, és nyers mérésként hajtaná végre (a nyers pontokat lecserélné),
 * ezért a felület csak ennél a képességnél kér ellenőrző mérést.
 */
export function hasRoomVerifyCap(caps: readonly string[]): boolean {
  return caps.includes(ROOM_VERIFY_CAP);
}

/** S5-2: a polaritás-ellenőrzés négy mezője az eredményből. */
export interface LrBassFields {
  jNormal: number;
  jInverted: number;
  level: LrPolarityLevel;
  band: [number, number];
}

const LR_LEVELS: readonly string[] = ["none", "bass_only", "broadband_only", "both"];

/** A négy mező egyben; `null`, ha bármelyik hiányzik vagy ismeretlen (régebbi motor, IR nélküli mérés). */
export function lrBassFields(res: MeasurementResultMessage | null | undefined): LrBassFields | null {
  const n = res?.lr_bass_j_normal;
  const i = res?.lr_bass_j_inverted;
  const level = res?.lr_polarity_level;
  const band = res?.lr_bass_band_hz;
  if (typeof n !== "number" || typeof i !== "number" || !Number.isFinite(n) || !Number.isFinite(i)) return null;
  if (!level || !LR_LEVELS.includes(level) || !Array.isArray(band) || band.length !== 2) return null;
  return { jNormal: n, jInverted: i, level, band: [band[0], band[1]] };
}

/** L4: az összeg-mérés ellenőrző pontjainak tárolókulcsa (újratöltés után is igaz felirathoz). */
export const VERIFY_SUM_STORAGE_KEY = "aq5.verifySumIds";

/** A szobamérés választott helyi mikrofonja. */
export const ROOM_MIC_STORAGE_KEY = "aq5.roomMic";

function readVerifySumIds(): number[] | null {
  try {
    const raw = typeof localStorage !== "undefined" ? localStorage.getItem(VERIFY_SUM_STORAGE_KEY) : null;
    if (!raw) return null;
    const v: unknown = JSON.parse(raw);
    return Array.isArray(v) && v.length > 0 && v.every((x) => Number.isInteger(x)) ? (v as number[]) : null;
  } catch {
    return null;
  }
}

function writeVerifySumIds(ids: number[] | null): void {
  try {
    if (ids && ids.length > 0) localStorage.setItem(VERIFY_SUM_STORAGE_KEY, JSON.stringify(ids));
    else localStorage.removeItem(VERIFY_SUM_STORAGE_KEY);
  } catch {
    /* a tároló nem elérhető: a felirat ebben a munkamenetben akkor is igaz */
  }
}

/**
 * L4: a mostani ellenőrző kör összeg-mérés-e (a két hangfal együtt): az eredmény ellenőrző pontjai pontosan az
 * összeg-mérés pontjai. Más (bal / jobb / mindkét csatorna) ellenőrzés után az id-k már nem egyeznek.
 */
export function isSumVerifyRound(
  res: Pick<MeasurementResultMessage, "verify_points"> | null | undefined,
  ids: readonly number[] | null
): boolean {
  const v = res?.verify_points;
  if (!ids || !Array.isArray(v) || v.length === 0 || v.length !== ids.length) return false;
  return v.every((p, i) => p.id === ids[i]);
}

/**
 * U3: a finomító kör alkalmazási terve: melyik csatornára, közös vagy külön bal / jobb EQ-val, melyik sávlista, és az
 * elküldendő előerősítés. Az alkalmazás (`applyRoomRefine`) és az inspektor javaslattáblázata (U3d) is ezt használja,
 * így a táblázat pontosan azt mutatja, ami kattintásra a láncba kerül.
 */
export interface RoomRefinePlan {
  channel: "both" | "left" | "right";
  split: boolean;
  bands: RefineBand[];
  bandsR?: RefineBand[];
}

/** A lánc mostani sávjai a finomító sáv alakjában (az előerősítés-számításhoz és az összevetéshez). */
export function eqPayloadToRefineBand(b: EqBandPayload): RefineBand {
  return { type: b.type, freq: b.freq, gainDb: b.gain, q: b.q, mode: b.mode, slope: b.slope, width: b.width };
}

/**
 * A terv, vagy `null`, ha nincs alkalmazható javaslat: fájlból betöltött mérés (a motor lánca már más lehet),
 * leállás, hiányzó kör, telefonos mérés (K30), vagy ismeretlen csatorna külön bal / jobb EQ mellett.
 */
export function planRoomRefine(
  r: Pick<RoomCorrectionState, "result" | "loadedFromFile" | "eqMode" | "verifyChannel" | "headroomDb">,
  dsp: Pick<ReturnType<typeof useDspStore.getState>, "eqSplit" | "bands" | "bandsR">
): { round: number; plan: RoomRefinePlan; preampDb: number } | null {
  const res = r.result;
  if (!res || r.loadedFromFile || res.refine_stop_reason || phoneNoticeKey(res)) return null;
  const round = res.refine_round;
  if (typeof round !== "number" || !Number.isFinite(round)) return null;

  const avg = Array.isArray(res.refine_bands) ? res.refine_bands : null;
  const lrL = Array.isArray(res.refine_bands_left) ? res.refine_bands_left : null;
  const lrR = Array.isArray(res.refine_bands_right) ? res.refine_bands_right : null;

  // A motor a lánc szerint ad listát (`measurement_session.hpp`, evaluateRefine):
  // - csak L/R: külön bal / jobb EQ „both” ellenőrző pontokkal → csatornánként;
  // - átlag és L/R: közös EQ „both” pontokkal → a felhasználó EQ-módja dönt (mint az alapkorrekciónál);
  // - csak átlag: közös EQ, vagy egy csatornás ellenőrző pontok → a mért csatornára (a másik csatorna marad).
  let plan: RoomRefinePlan | null = null;
  if (lrL !== null && lrR !== null && (avg === null || r.eqMode === "split")) {
    plan = { channel: "both", split: true, bands: lrL, bandsR: lrR };
  } else if (avg !== null) {
    const vch = r.verifyChannel;
    if (vch === "left" || vch === "right") plan = { channel: vch, split: false, bands: avg };
    // Külön bal / jobb EQ-nál a közös alkalmazás a másik csatorna EQ-ját is felülírná: ismeretlen csatornával nem
    else if (!dsp.eqSplit) plan = { channel: "both", split: false, bands: avg };
  }
  if (!plan) return null;

  // D3 (G7): a motoré és a „Tartalék” képlet kisebbike. A változatlan csatorna mostani sávjai is számítanak, mert
  // az előerősítés közös.
  let otherBands: RefineBand[] | undefined;
  if (plan.channel === "left") otherBands = (dsp.eqSplit ? dsp.bandsR : dsp.bands).map(eqPayloadToRefineBand);
  else if (plan.channel === "right") otherBands = dsp.bands.map(eqPayloadToRefineBand);
  const preampDb = computeRefinePreampDb(plan.bands, plan.bandsR ?? otherBands, res.refine_preamp_db, r.headroomDb);
  return { round, plan, preampDb };
}

/**
 * U3d: melyik korrekciós simítással készültek a látható görbék. Élő mérésnél a mostani beállítás (a motor ezzel
 * számol újra); fájlból betöltöttnél a mentéskori, és ha a fájl nem tartalmazza: `null` (a felirat nem állít simítást).
 */
export function roomCurveSmoothing(
  r: Pick<RoomCorrectionState, "loadedFromFile" | "loadedSmoothing" | "smoothing">
): RoomSmoothing | null {
  return r.loadedFromFile ? r.loadedSmoothing : r.smoothing;
}

/** U3: a `startMeasurement({ verify: true })` hibakódja, ha a motor nem ismeri az ellenőrző mérést. */
export const VERIFY_UNSUPPORTED = "VERIFY_UNSUPPORTED";

/**
 * U3 (D4): hová lép vissza a „Visszavonás”: egy korábbi körre (`round`), a korrekció előtti állapotra (`before`),
 * vagy nincs mit visszavonni (`null`). A felirat ebből készül.
 */
export function roomUndoTarget(
  r: Pick<RoomCorrectionState, "refineUndo" | "preApplySnapshot">
): { kind: "round"; round: number } | { kind: "before" } | null {
  const top = r.refineUndo[r.refineUndo.length - 1];
  if (top) return { kind: "round", round: top.round };
  return r.preApplySnapshot ? { kind: "before" } : null;
}

export interface RoomCorrectionState {
  /** F3: az „Új mérés” dialógus lépése (mikrofon → hangszint → mérés) */
  step: 1 | 2 | 3;
  devicesAvailable: boolean;
  inputs: AudioInputDeviceInfo[];
  selectedMicId: string;
  /**
   * K2: a felhasználó maga választott mikrofont (ekkor a felület nem vált át magától az ajánlott telefonos
   * mikrofonra); `micAutoSelected`: a jelenlegi választás az ajánlás alapján, magától történt (a mikrofon
   * eltűnésekor ezért vissza is áll az alapértelmezettre).
   */
  micUserChose: boolean;
  micAutoSelected: boolean;
  /** K12: a kiválasztott mikrofon utoljára látott neve: ha eltűnik a listából, ezt írjuk ki (nem az azonosítót) */
  micLastSeen: LastSeenMic | null;
  channel: RoomChannel;
  /**
   * A böngészőben tárolt (régi) kalibráció. Ha a motornak van kalibrációtára (caps „mic_cal_store”), ez csak az
   * át nem költöztetett tartalék; a tárbeli kötés elsőbbséget élvez (`micStore`).
   */
  cal: StoredMicCalibration | null;
  calError: string | null;

  // 2. lépés: Szintellenőrzés (F-064)
  levelDb: number; // -40..-6 dBFS, alap -20
  levelCheckRunning: boolean;
  micPeakDb: number | null;
  micHoldDb: number | null;
  micAgcWarning: boolean;
  /** S3: a szintpróba mikrofonjának nyers módja és hangjavításai (`mic_level`; csak Windowson, helyi mikrofonnál) */
  micRaw: MicRawState | null;
  micFx: MicFxState | null;
  /** S3 (D6 = A): „Brumm kivonása a következő méréseknél”; csak a mérési ablak bezárásáig él */
  removeHum: boolean;

  // 3. lépés: Mérés (F-065)
  sweepRunning: boolean;
  sweepProgress: number; // 0..1
  sweepStepId: string;
  appendNextPoint: boolean;
  pointCount: number;
  points: MeasurementPointSummary[];
  measureError: string | null;
  /** K2: a motor hibaszövege (csak a `MIC_platform` kijelzéséhez: a telefon saját oka); a hibakóddal együtt állítódik */
  measureErrorMessage: string | null;
  /** K2: a legutóbbi szintpróba / mérés telefonos mikrofonról jött */
  remoteLevel: boolean;

  /** F3: a 3. lépés végén a felvett pont (a „Kész” sorhoz); új mérésnél, lépésváltáskor törlődik */
  measureDone: { pointId: number; no: number; snr: number } | null;

  // Eredmény & finomhangolás (F-066; F3 óta a Mérés nézet inspektorában)
  result: MeasurementResultMessage | null;
  /** F3: mikor érkezett az eredmény (a „frissítve hh:mm” felirathoz) */
  resultAt: number | null;
  /**
   * S5-2: a legutóbbi ellenőrző mérés polaritás-ellenőrzése. A `result` négy mezője a nyers mérésé marad (az a bekötést
   * mutatja), mert a szoftveres megfordítás csak az ellenőrző mérésben szól. `swapped`: a motor szerint a mérés
   * végén a két csatorna egymáshoz képest meg volt-e fordítva (ha ez azóta változott, az eredmény már nem érvényes).
   */
  lrPolarityCheck: (LrBassFields & { swapped: boolean }) | null;
  eqMode: RoomEqMode;
  target: RoomTargetModel;
  /**
   * Igaz, amíg a felhasználó maga nem választott célt (és nem betöltött fájlból vagy a motor `tune` mezőjéből jött):
   * ilyenkor új, kalibráció nélküli nyers méréssorozatnál `room_preserve` lesz az alap, majd új kalibrált sorozatnál
   * visszaáll `room_balanced`-ra.
   */
  targetAuto: boolean;
  bassDb: number;
  trebleDb: number;
  kneeHz: number;
  smoothing: RoomSmoothing;
  /**
   * U3d: fájlból betöltött mérésnél a mentéskor érvényes korrekciós simítás (a mentett fájl `correction_smoothing`
   * mezője; régebbi fájlban nincs: `null`). A görbék e szerint simítottak, nem a mostani `smoothing` szerint.
   */
  loadedSmoothing: RoomSmoothing | null;
  headroomDb: number; // -12..-1, alap -4
  /** A javaslat felhasználó által kikapcsolt szűrői (alapból egy sem); csak az alkalmazáskor számít, a motor nem tud róla. */
  bandOff: RoomBandOff;
  /** A `bandOff` az utolsó alkalmazáskor (az alkalmazott korrekció A/B-becsléséhez). */
  appliedBandOff: RoomBandOff;

  // 5. lépés: Alkalmazás (F-067)
  applied: boolean;
  appliedPreampDb: number | null;
  /**
   * Az utoljára alkalmazott korrekció sávjai (mindkét csatornáé együtt): ezekhez képest „saját” a lánc többi sávja.
   * `null`: nincs alkalmazva, vagy nem ismert.
   */
  appliedBands: EqBandPayload[] | null;
  abOriginal: boolean;
  preApplySnapshot: RoomPreApplySnapshot | null;
  /** Ha a Részletes korrekció az alkalmazott: a szűrőfájlja; `null`: az Egyszerű (EQ-szűrők) vagy semmi. */
  appliedDetailed: AppliedDetailed | null;

  // U3: ellenőrző mérés és finomító kör
  /**
   * U3b: a párbeszédablak 3. lépése ellenőrző módban van (a mérőgomb `verify: true`-t küld, a csatorna a nyers
   * mérésé). Az „Új mérés…” (nyers) belépés kikapcsolja.
   */
  verifyMode: boolean;
  /** A futó (vagy utolsó elindított) mérés ellenőrző mérés. */
  verifyRunning: boolean;
  /**
   * Az ellenőrző pontok csatornája (a finomítás csatornaválasztásához). `null`: nincs ellenőrző pont, vagy a pontok
   * csatornája vegyes.
   */
  verifyChannel: RoomChannel | null;
  /**
   * L4: ha a mostani ellenőrző kör összeg-mérés (a két hangfal együtt), annak ellenőrző pontjai (`verify_points` id-k).
   * A motor a pontok csatornáját nem küldi, ezért a felület jegyzi meg (a böngésző tárolójában is, újratöltés után is);
   * a felirat csak akkor mondja „összeg-mérés”-nek, ha a mostani ellenőrző pontok pontosan ezek (`isSumVerifyRound`).
   */
  verifySumIds: number[] | null;
  /** G3: az ellenőrző mérés „Kész” sora (a most felvett ellenőrző pont); a nyers `measureDone` mintájára. */
  verifyDone: { pointId: number; no: number; snr: number } | null;
  /**
   * A legutóbbi korrekció nélküli (nyers) mérés mikrofonja és kalibrációja (az ellenőrző mérés figyelmeztetéséhez,
   * ha a mikrofon azóta más). `calKey`: a tárbeli `cal_id`, különben a böngészőben tárolt kalibráció fájlneve.
   */
  rawMeasureMic: { micId: string; calKey: string | null } | null;
  /** D4: az alkalmazott finomító körök visszavonási pontjai (a legutóbbi a végén). */
  refineUndo: RoomRefineUndoEntry[];
  /** Az utoljára alkalmazott finomító kör száma (`refine_round`); a következő ellenőrző eredmény törli. */
  refineAppliedRound: number | null;

  // R0: a mért impulzusválasz (IR) megtartása, mentése, exportja
  /** „Zengés” mód: hosszabb mérőjel (8 s) és lecsengés (4 s) */
  reverbMode: boolean;
  /** A mérőjel választott hossza (s); „Zengés” módban legalább ROOM_REVERB_SWEEP_SEC megy ki (roomSweepSec) */
  sweepSec: RoomSweepSec;
  /** Folyamatban lévő IR-művelet: `<pont>:<csatorna>:<save|load|txt|wav>` */
  irBusy: string | null;
  /** Az utolsó IR-művelet hibája (a motor kódja) */
  irError: { key: string; code: string } | null;
  /** Elmentett IR-ek: `<pont>:<csatorna>` → a profil neve */
  irSaved: Record<string, string>;
  /** Az utolsó mérésnél ennek a pontnak az IR-je törlődött (legfeljebb 10 pont IR-je marad) */
  irDroppedPointId: number | null;

  // R1: elemzések a megtartott IR-ből (`<pont>:<csatorna>:<fajta>` → állapot és eredmény)
  analysis: Record<string, RoomAnalysisEntry>;
  /**
   * B2a: a közös többletfázis (`excess_common`) eredményei; kulcs: `excess:<csatorna>:<id-k>:lo<…>:hi<…>:c<…>`.
   * Külön hely, mert a `room.analysis` kulcsai ponthoz kötöttek (a `pruneAnalysisForPoints` az első tagot pontnak veszi).
   * Az eredmény eldobódik, ha a kérés valamelyik pontja már nincs meg IR-rel (törlés, új sorozat, betöltés, elveszett IR).
   */
  excessCommon: Record<string, ExcessCommonEntry>;
  /** J1: igaz, ha az aktuális mérés mentett fájlból lett betöltve (abban nincs impulzusválasz). */
  loadedFromFile: boolean;
  /** N8: a lemezre mentés állapota a motor legutóbbi üzenetéből; `null`: folyamatban, vagy a motor nem küldi. */
  saveState: MeasurementSaveState | null;
  /** J1: igaz, amíg a motorral folyó pontlista-szinkron (`measurement_recompute`) válaszra vár. */
  pointsSyncing: boolean;
}

/** „Zengés” mód paraméterei: hosszabb sweep a jobb jel-zaj viszonyért, és 4 s lecsengés (a motor felső határa). */
export const ROOM_REVERB_SWEEP_SEC = 8;
export const ROOM_REVERB_TAIL_SEC = 4;

/** A választható mérőjel-hosszak (s). Az első az alap; a motor 0,5–15 s-ot fogad (`ws_bridge.hpp`, „duration”). */
export const ROOM_SWEEP_SECS = [3, 6, 12] as const;
export type RoomSweepSec = (typeof ROOM_SWEEP_SECS)[number];

/** A motornak küldött mérőjel-hossz: a „Zengés” mód a választott hosszat nem rövidíti, csak 8 s-ra emeli. */
export function roomSweepSec(r: { sweepSec: RoomSweepSec; reverbMode: boolean }): number {
  return r.reverbMode ? Math.max(ROOM_REVERB_SWEEP_SEC, r.sweepSec) : r.sweepSec;
}

/**
 * Ennyivel tart tovább egy mérés, mint az alaphosszal ugyanebben a módban (s). Két csatornánál a motor a mérőjelet
 * kétszer játssza le (előbb a bal, aztán a jobb), ezért a többlet is kétszeres.
 */
export function roomSweepExtraSec(r: { sweepSec: RoomSweepSec; reverbMode: boolean; channel: RoomChannel }): number {
  const base = roomSweepSec({ sweepSec: ROOM_SWEEP_SECS[0], reverbMode: r.reverbMode });
  return (roomSweepSec(r) - base) * (r.channel === "both" ? 2 : 1);
}

export type RoomIrOp = "save" | "load" | "txt" | "wav";

export interface BurnInState {
  running: boolean;
  stopping: boolean;
  durationMin: number;
  elapsedSec: number;
  totalSec: number;
  done: boolean;
  error: string | null;
  savedModules: Partial<Record<DspModuleId, boolean>> | null;
}

/** A motor üzenetéből vagy a helyi tárból: mindig teljes alak (négy kategória, eszközlista csak szöveges értékkel). */
export function normAutoProfileConfig(raw: unknown): AutoProfileConfig {
  const o = raw && typeof raw === "object" ? (raw as Record<string, unknown>) : {};
  const m = o.mappings && typeof o.mappings === "object" ? (o.mappings as Record<string, unknown>) : {};
  const devices: Record<string, string> = {};
  if (o.devices && typeof o.devices === "object" && !Array.isArray(o.devices)) {
    for (const [k, v] of Object.entries(o.devices as Record<string, unknown>)) {
      if (k && typeof v === "string" && v) devices[k] = v;
    }
  }
  return {
    enabled: Boolean(o.enabled),
    mappings: {
      headphones: String(m.headphones ?? ""),
      speakers: String(m.speakers ?? ""),
      usb_dac: String(m.usb_dac ?? ""),
      bluetooth: String(m.bluetooth ?? ""),
    },
    devices,
  };
}

function readAutoProfileStorage(): AutoProfileConfig {
  try {
    const raw = localStorage.getItem(STORAGE_AUTO_PROFILE);
    if (raw) return normAutoProfileConfig(JSON.parse(raw));
  } catch {
    // Alapértelmezett
  }
  return normAutoProfileConfig(null);
}

function writeAutoProfileStorage(cfg: AutoProfileConfig): void {
  try {
    localStorage.setItem(STORAGE_AUTO_PROFILE, JSON.stringify(cfg));
  } catch {
    // Figyelmen kívül hagyható
  }
}

function readMicCalStorage(micId: string): StoredMicCalibration | null {
  try {
    const raw = localStorage.getItem(STORAGE_MIC_CAL_PREFIX + (micId || "default"));
    if (!raw) return null;
    const obj = JSON.parse(raw) as StoredMicCalibration;
    if (obj && obj.fileName && obj.parsed?.ok && Array.isArray(obj.parsed.points)) {
      return obj;
    }
  } catch {
    // Figyelmen kívül hagyható
  }
  return null;
}

/**
 * A felhasználó által választott helyi mikrofon (a felület saját tárolójában): a felület újraindítása után is ez marad
 * kiválasztva, hogy a folytatott sorozat ne váltson csendben az alapértelmezettre. Az alapértelmezett és a telefonos
 * mikrofont nem jegyzi meg (az utóbbi csak élő párosítással érhető el).
 */
export function readRoomMicStorage(): string | null {
  try {
    const id = localStorage.getItem(ROOM_MIC_STORAGE_KEY);
    return id && id !== "default" && !id.startsWith("remote:") ? id : null;
  } catch {
    return null;
  }
}

function writeRoomMicStorage(id: string): void {
  try {
    if (id !== "default" && !id.startsWith("remote:")) localStorage.setItem(ROOM_MIC_STORAGE_KEY, id);
    else localStorage.removeItem(ROOM_MIC_STORAGE_KEY);
  } catch {
    // tároló nélkül a választás csak a munkamenetig él
  }
}

/** K12: a kiválasztott mikrofon neve (a felület saját tárában), hogy eltűnve is olvasható maradjon. */
export const ROOM_MIC_NAME_STORAGE_KEY = "aq5.roomMicName";

export function readRoomMicName(): LastSeenMic | null {
  try {
    const raw = localStorage.getItem(ROOM_MIC_NAME_STORAGE_KEY);
    const v = raw ? (JSON.parse(raw) as LastSeenMic) : null;
    return v && typeof v.id === "string" && typeof v.name === "string" ? v : null;
  } catch {
    return null;
  }
}

function writeRoomMicName(seen: LastSeenMic): void {
  try {
    localStorage.setItem(ROOM_MIC_NAME_STORAGE_KEY, JSON.stringify(seen));
  } catch {
    // tároló nélkül a név csak a munkamenetig él
  }
}

function writeMicCalStorage(micId: string, cal: StoredMicCalibration | null): void {
  try {
    const key = STORAGE_MIC_CAL_PREFIX + (micId || "default");
    if (!cal) localStorage.removeItem(key);
    else localStorage.setItem(key, JSON.stringify(cal));
  } catch {
    // Figyelmen kívül hagyható
  }
}

/**
 * A mérés kalibrációs mezői (`start_measurement`).
 * - Van kalibrációtár (caps „mic_cal_store”): a mikrofon saját kötése `cal_id`-ként. Ha a felület nem lát kötést,
 *   nem küld semmit (a motor a saját kötését használja; a `cal_id: null` kifejezett „nincs kalibráció” lenne).
 *   Ha a mikrofonhoz még át nem költöztetett, böngészőben tárolt kalibráció tartozik, az a régi úton (`cal_points`)
 *   megy, hogy a mérés ne fusson csendben kalibráció nélkül.
 * - Régi motor: a böngészőben tárolt kalibráció pontjai, mint eddig.
 */
export function calFieldsForMeasurement(r: RoomCorrectionState): {
  cal_id?: string;
  cal_points?: Array<{ freq: number; db: number }>;
} {
  const legacyPoints = () => {
    const pts = r.cal?.parsed.points;
    return pts && pts.length >= 3 ? { cal_points: pts.map((p) => ({ freq: p.freq, db: p.db })) } : {};
  };
  if (!hasMicCalStore(useDspStore.getState().caps)) return legacyPoints();
  const bound = useMicStore.getState().bindings[micKeyForInput(r.selectedMicId || "default")];
  if (bound) return { cal_id: bound };
  // Csak akkor tartalék, ha a böngészőben tényleg még ott van (az átköltöztetés törli)
  return readMicCalStorage(r.selectedMicId || "default") ? legacyPoints() : {};
}

// Globális runtime referenciák a Burn-in AudioContexthez és IR feltöltési ígéretekhez
let burnCtx: AudioContext | null = null;
let burnNode: AudioWorkletNode | null = null;
let burnWakeLock: { release?: () => Promise<void> } | null = null;
let burnRecoveredOnce = false;
let recomputeTimer: ReturnType<typeof setTimeout> | null = null;

const pendingIrResolvers = new Map<string, (ok: boolean) => void>();

export function waitForIrStored(id: string, timeoutMs = 20000): Promise<boolean> {
  return new Promise((resolve) => {
    const timer = window.setTimeout(() => {
      pendingIrResolvers.delete(id);
      resolve(false);
    }, timeoutMs);
    pendingIrResolvers.set(id, (ok) => {
      window.clearTimeout(timer);
      resolve(ok);
    });
  });
}

async function releaseBurnAudioResources(): Promise<void> {
  try {
    burnNode?.disconnect();
  } catch {}
  burnNode = null;
  if (burnCtx) {
    try {
      await burnCtx.close();
    } catch {}
    burnCtx = null;
  }
  if (burnWakeLock) {
    try {
      await burnWakeLock.release?.();
    } catch {}
    burnWakeLock = null;
  }
  setNativeKeepAwake(false);
}

/** A kész szobai célgörbék kezdőértékei. */
export const ROOM_TARGET_DEFAULTS: Readonly<Record<RoomTargetModel, Readonly<{ bassDb: number; trebleDb: number; kneeHz: number }>>> = {
  room_balanced: { bassDb: 4.0, trebleDb: -3.0, kneeHz: 160 },
  room_warm: { bassDb: 6.0, trebleDb: -3.0, kneeHz: 160 },
  flat: { bassDb: 0.0, trebleDb: 0.0, kneeHz: 160 },
  room_preserve: { bassDb: 0.0, trebleDb: 0.0, kneeHz: 160 },
};
/** A mérőhang szintje (dBFS) és a hangerő-tartalék (dB) alapértéke. */
export const DEFAULT_ROOM_LEVEL_DB = -20;
export const DEFAULT_ROOM_HEADROOM_DB = -4;

const DEFAULT_ROOM: RoomCorrectionState = {
  step: 1,
  devicesAvailable: true,
  inputs: [],
  selectedMicId: readRoomMicStorage() ?? "default",
  micUserChose: readRoomMicStorage() !== null,
  micAutoSelected: false,
  micLastSeen: readRoomMicName(),
  channel: "both",
  cal: readMicCalStorage(readRoomMicStorage() ?? "default"),
  calError: null,

  levelDb: DEFAULT_ROOM_LEVEL_DB,
  levelCheckRunning: false,
  micPeakDb: null,
  micHoldDb: null,
  micAgcWarning: false,
  micRaw: null,
  micFx: null,
  removeHum: false,

  sweepRunning: false,
  sweepProgress: 0,
  sweepStepId: "",
  appendNextPoint: false,
  pointCount: 0,
  points: [],
  measureError: null,
  measureErrorMessage: null,
  remoteLevel: false,
  measureDone: null,

  result: null,
  resultAt: null,
  lrPolarityCheck: null,
  eqMode: "split",
  target: "room_balanced",
  targetAuto: true,
  ...ROOM_TARGET_DEFAULTS.room_balanced,
  smoothing: "var",
  loadedSmoothing: null,
  headroomDb: DEFAULT_ROOM_HEADROOM_DB,
  bandOff: ROOM_BANDS_ALL_ON,
  appliedBandOff: ROOM_BANDS_ALL_ON,

  applied: false,
  appliedPreampDb: null,
  appliedBands: null,
  abOriginal: false,
  preApplySnapshot: null,
  appliedDetailed: null,

  verifyMode: false,
  verifyRunning: false,
  verifyChannel: null,
  verifySumIds: readVerifySumIds(),
  verifyDone: null,
  rawMeasureMic: null,
  refineUndo: [],
  refineAppliedRound: null,

  reverbMode: false,
  sweepSec: ROOM_SWEEP_SECS[0],
  irBusy: null,
  irError: null,
  irSaved: {},
  irDroppedPointId: null,
  analysis: {},
  excessCommon: {},
  loadedFromFile: false,
  saveState: null,
  pointsSyncing: false,
};

/**
 * A lánc mostani állapota a szobakorrekció visszavonásához (EQ, előerősítés, limiter, késleltetés, polaritás).
 * `limiterAutoOn`: az alkalmazás kapcsolja be a limitert (csak akkor állítjuk vissza).
 */
function takeRoomSnapshot(limiterAutoOn: boolean): RoomPreApplySnapshot {
  const dsp = useDspStore.getState();
  return {
    bands: dsp.bands.map((b) => ({ ...b })),
    bandsR: dsp.bandsR.map((b) => ({ ...b })),
    eqSplit: dsp.eqSplit,
    preamp: dsp.preamp,
    eqOn: dsp.modules.eq,
    limiterOn: dsp.modules.limiter,
    limiterAutoOn,
    ...delaysWithoutAlign(),
    invertL: dsp.outstage.invertL,
    invertR: dsp.outstage.invertR,
    conv: takeConvolver(),
  };
}

/** A futó „Hallgasd meg” próba lezárása (detailedStore): mérés, alkalmazás és visszavonás előtt a próba előtti lánc áll vissza. */
let endRoomTrial: () => Promise<void> | null = () => null;
export function registerRoomTrialEnder(end: () => Promise<void> | null): void {
  endRoomTrial = end;
}
/** `run` azonnal, vagy ha próba fut, a lánc teljes visszaállása után. `true`: halasztva. */
function afterRoomTrial(run: () => void): boolean {
  const ending = endRoomTrial();
  if (!ending) return false;
  void ending.then(run);
  return true;
}

/** Részletes után: a Convolver a felhasználó beállítását és szűrőjét kapja vissza, utána a szűrőfájlunk törölhető. */
function restoreUserConvolver(snap: RoomPreApplySnapshot, on: boolean, oursId: string): void {
  const c = snap.conv;
  if (!c) {
    useDspStore.getState().setModuleEnabled("convolver", false);
    return;
  }
  // Az építést nem várja meg: egy közben indított új alkalmazás ugyanezt a fájlt használhatja, és azt nem törölheti
  void switchConvolver({ params: c.params, irId: c.ir?.id ?? null, on, compare: c.compare, ours: false, awaitBuild: false }).then(() =>
    deleteIrIfUnused(oursId, [c.ir?.id])
  );
}

/** A pillanatkép visszaírása a motorba (az alapkorrekció és a finomító körök visszavonása is ezt használja). */
function restoreRoomSnapshot(snap: RoomPreApplySnapshot, abOriginal: boolean): void {
  // A felület saját EQ-állapota is a pillanatképre áll (mint az importálásnál): a motor a `set_eq`-et a küldőnek
  // nem tükrözi vissza, így különben az EQ-nézet és az „Ellenőrzés” táblázata a visszavont sávokat mutatná (U4)
  useDspStore.setState({
    bands: snap.bands.map((b) => ({ ...b })),
    bandsR: snap.eqSplit ? snap.bandsR.map((b) => ({ ...b })) : [],
    eqSplit: snap.eqSplit,
    preamp: snap.preamp,
  });
  sendEngineMessage({
    type: "set_eq",
    bands: snap.bands,
    preamp: snap.preamp,
    split: snap.eqSplit ? 1 : 0,
    ...(snap.eqSplit ? { bandsR: snap.bandsR } : {}),
  });
  sendEngineMessage({ type: "set_preamp", val: snap.preamp });
  const dsp = useDspStore.getState();
  // Az A/B „Eredeti” állása a motorban is megszűnik (bekapcsolva maradó EQ-nál a motor magától nem törli)
  if (abOriginal) dsp.setModuleCompare("eq", false);
  dsp.setModuleEnabled("eq", snap.eqOn);
  // A limitert csak akkor állítjuk vissza, ha az alkalmazás kapcsolta be; akkor viszont a felület saját
  // kapcsolóállásától függetlenül (a motor a változatlan értéket nem alkalmazza újra)
  if (snap.limiterAutoOn) withoutChainAutosave(() => dsp.setModuleEnabled("limiter", snap.limiterOn));
  // Késleltetés és polaritás: az alkalmazás a mérés értékeit írta be. Mindig megy (a motor a változatlan
  // értéket nem alkalmazza újra), így akkor is helyreáll, ha az alkalmazás utáni állapot még nem ért ide.
  // Az élő bal–jobb igazítás a korrekció visszavonása után is megmarad
  const delays = useLrAlignStore.getState().delaysAfterUndo(snap);
  withoutChainAutosave(() =>
    dsp.setOutstage({
      delayL: delays.delayL,
      delayR: delays.delayR,
      invertL: snap.invertL,
      invertR: snap.invertR,
    })
  );
  useLrAlignStore.getState().reassert();
}

/** R1: a kérés azonosítója (`req`) → az elemzés kulcsa; a válasz és a hiba ezzel párosul. */
const analysisReqs = new Map<string, string>();
const analysisTimers = new Map<string, ReturnType<typeof setTimeout>>();
let analysisSeq = 0;
/** A motor legfeljebb 8 kérést sorol; a lassú (Pi) gépen a harmadoktáv több másodperc is lehet. */
const ANALYSIS_TIMEOUT_MS = 60000;

function forgetAnalysisReq(req: string): void {
  analysisReqs.delete(req);
  const t = analysisTimers.get(req);
  if (t) clearTimeout(t);
  analysisTimers.delete(req);
}

/** B2a: a közös többletfázis függő kérései (`req` → a `room.excessCommon` kulcsa), külön a ponthoz kötött elemzésektől. */
const excessReqs = new Map<string, string>();
const excessTimers = new Map<string, ReturnType<typeof setTimeout>>();

function forgetExcessReq(req: string): void {
  excessReqs.delete(req);
  const t = excessTimers.get(req);
  if (t) clearTimeout(t);
  excessTimers.delete(req);
}

/** Minden függő elemzési kérés lezárása (a közös többletfázisé is: ugyanazok az események teszik elavulttá). */
function dropAllAnalysisReqs(): void {
  for (const req of [...analysisReqs.keys()]) forgetAnalysisReq(req);
  for (const req of [...excessReqs.keys()]) forgetExcessReq(req);
}

/**
 * B2a: a közös többletfázis eredménye csak addig érvényes, amíg a kérés minden pontja megvan IR-rel. A többi bejegyzés
 * (és függő kérése) kikerül; ha semmi nem változott, ugyanazt az objektumot adja vissza.
 */
function pruneExcessForPoints(
  prev: Record<string, ExcessCommonEntry>,
  points: readonly MeasurementPointSummary[]
): Record<string, ExcessCommonEntry> {
  const irIds = new Set(points.filter((p) => p.has_ir).map((p) => p.id));
  const next: Record<string, ExcessCommonEntry> = {};
  let changed = false;
  for (const [k, e] of Object.entries(prev)) {
    if (e.request.pointIds.every((id) => irIds.has(id))) next[k] = e;
    else {
      forgetExcessReq(e.req);
      changed = true;
    }
  }
  return changed ? next : prev;
}

/**
 * J1: eltávolítja a gyorsítótárból a listából hiányzó vagy IR nélküli (`has_ir: false`) pontok elemzéseit,
 * és lezárja a hozzájuk tartozó függő kéréseket is.
 */
function pruneAnalysisForPoints(
  prevAnalysis: Record<string, RoomAnalysisEntry>,
  points: readonly MeasurementPointSummary[]
): Record<string, RoomAnalysisEntry> {
  const irIds = new Set(points.filter((p) => p.has_ir).map((p) => p.id));
  const next: Record<string, RoomAnalysisEntry> = {};
  for (const [k, e] of Object.entries(prevAnalysis)) {
    if (irIds.has(Number(k.split(":")[0]))) next[k] = e;
    else forgetAnalysisReq(e.req);
  }
  return next;
}

/**
 * J1: pontonként legfeljebb egyszeri újraszinkron `IR_NOT_FOUND` elemzési hibánál (végtelen ciklus ellen).
 * Újracsatlakozáskor, új (nem hozzáfűzött) méréskor, törléskor és fájlbetöltéskor ürül.
 */
const irResyncedPoints = new Set<number>();

/**
 * F3: függő pontlista-lekérés (mező nélküli `measurement_recompute`). Amíg függ, a motor „analysis” lépésű hibája
 * (`NO_POINTS`, `BUSY`, `NOT_IMPLEMENTED`) nem mérési hiba, hanem azt jelenti, hogy most nincs mit megmutatni.
 */
let syncPending = false;
let syncTimer: ReturnType<typeof setTimeout> | null = null;
let syncSet: RoomSetter | null = null;
const SYNC_TIMEOUT_MS = 10000;

function clearSyncTimer(): void {
  syncPending = false;
  if (syncTimer) clearTimeout(syncTimer);
  syncTimer = null;
}

function endSync(set?: RoomSetter): void {
  clearSyncTimer();
  const apply = set ?? syncSet;
  if (apply) {
    apply((prev) => (prev.room.pointsSyncing ? { room: { ...prev.room, pointsSyncing: false } } : prev));
  }
}

/** Mentés után azonnal a konvolverbe töltendő IR-ek (`<pont>:<csatorna>`) */
const pendingIrLoad = new Set<string>();
/** A mentéskor kért (lefordított) profilnév */
const pendingIrName = new Map<string, string>();
/** A letöltésre kért IR-ek: csak a kért keretet mentjük fájlba */
const pendingIrWav = new Set<string>();
let irBusyTimer: ReturnType<typeof setTimeout> | null = null;
/** Ha a motor nem válaszol, ennyi idő után a gomb újra használható. */
const IR_BUSY_TIMEOUT_MS = 20000;

type RoomSetter = (fn: (prev: { room: RoomCorrectionState }) => { room: RoomCorrectionState }) => void;

/**
 * IR-profil betöltése a konvolverbe. A konvolvert az `ir_select` ELŐTT kapcsoljuk be: a motor az `ir_select` után
 * mindenkinek állapotot küld, és ha abban a konvolver még ki van kapcsolva, az felülírná a felület bekapcsolt
 * állapotát (a motorban közben bekapcsol, a felület mégis kikapcsoltat mutatna).
 */
function loadIrProfileIntoConvolver(profile: string): void {
  const dsp = useDspStore.getState();
  if (!dsp.modules.convolver) dsp.setModuleEnabled("convolver", true);
  dsp.selectPreset(profile);
}

function endIrBusy(set: RoomSetter): void {
  if (irBusyTimer) {
    clearTimeout(irBusyTimer);
    irBusyTimer = null;
  }
  set((prev) => ({ room: { ...prev.room, irBusy: null } }));
}

export interface ToolsState {
  // Automatikus profilváltó (F-069)
  autoProfile: AutoProfileConfig;
  /** Automatikus váltás előtt megőrzött, nem mentett hangzás: az új profil neve, és amire váltott (AutoKeptDialog). */
  autoKept: { kept: string; profile: string } | null;
  clearAutoKept: () => void;

  // Szobakorrekció (F-063 – F-067)
  room: RoomCorrectionState;

  // Burn-in (F-068)
  burnIn: BurnInState;

  // Bejövő üzenetek feldolgozása
  ingestServerMessage: (msg: ServerMessage) => void;
  /** Motor → felület bináris keret (R0: a mért IR `AEIR` kerete) */
  ingestBinary: (data: ArrayBuffer) => void;

  // Automatikus profilváltó akciók
  /** confirm: a „Mentve” üzenet a motor válaszára (auto_profile_config) jelenjen meg */
  saveAutoProfileConfig: (cfg: AutoProfileConfig, opts?: { confirm?: boolean }) => void;
  syncAutoProfileToEngine: () => void;
  /** „Ehhez az eszközhöz”: a profil a ténylegesen szóló kimenethez (üres profil: a hozzárendelés törlése). */
  assignProfileToDevice: (sink: SinkInfo, profile: string) => void;
  /** Profil átnevezésekor a kategória- és eszközhöz rendelések követik az új nevet. */
  renameProfileInAutoProfile: (oldName: string, newName: string) => void;

  // Szobakorrekció akciók
  setRoomStep: (step: 1 | 2 | 3) => void;
  /**
   * F3 / J1: a motor által megőrzött pontok és eredmény lekérése (új ablak, újracsatlakozás). A meglévő, mező nélküli
   * `measurement_recompute`: a motor a legutóbbi beállításával számol újra, és a `measurement_result`-ot küldi a
   * pontlistával; ha nincs pont, `measurement_error` `NO_POINTS` jön, mire a felület IR nélkülire állítja a pontokat
   * és törli az elemzési gyorsítótárat. Alapértelmezés szerint (újracsatlakozáskor) azonnal üríti a gyorsítótárat és a
   * függő kéréseket; `keepCache: true` csak az `IR_NOT_FOUND` utáni egyszeri újraszinkronnál használatos.
   */
  syncMeasurementPoints: (opts?: { keepCache?: boolean }) => void;
  selectRoomMic: (micId: string) => void;
  setRoomChannel: (ch: RoomChannel) => void;
  setRoomCal: (cal: StoredMicCalibration | null, error?: string | null) => void;
  setRoomLevelDb: (db: number) => void;
  startLevelCheck: () => void;
  stopLevelCheck: () => void;
  /** S3: a „Brumm kivonása a következő méréseknél” kapcsoló (a `start_measurement` `remove_hum` mezője) */
  setRemoveHum: (on: boolean) => void;
  /** `verify: true`: U1 ellenőrző mérés a korrekcióval (a telefonos mikrofonnal is megy, új mező nem kell) */
  /**
   * `sum: true` (L4, caps „measure_sum”): a két hangszóró együtt, ellenőrző mérésként (`channel: "sum"`, a mostani
   * ellenőrző pontok helyére, 1/6 oktávos simítással; utána a felhasználó simítása visszaáll).
   */
  startMeasurement: (opts?: { verify?: boolean; sum?: boolean }) => void;
  stopMeasurement: () => void;
  prepareNextPoint: () => void;
  /** F3: a következő mérés a meglévő pontokhoz adódik (`true`) vagy új sorozatot kezd (`false`). */
  setRoomAppend: (append: boolean) => void;
  /**
   * U3b: ellenőrző mód be / ki. Bekapcsoláskor a 3. lépés az első ellenőrző pontra áll (`append: false`: új kör), és
   * a csatorna a nyers mérésé (különben a motor `channel_mismatch`-et adna).
   */
  setRoomVerifyMode: (on: boolean) => void;
  /** U3b: a következő ellenőrző hely (a pont a mostani körhöz adódik, `append: true`). */
  prepareNextVerifyPoint: () => void;
  deleteMeasurementPoint: (pointId: number) => void;
  clearMeasurementPoints: () => void;
  setRoomEqMode: (mode: RoomEqMode) => void;
  /** A javaslat egy szűrőjének ki-be kapcsolása; `setAllRoomBandsOn`: mind be. A motornak nem küld semmit. */
  toggleRoomBand: (list: keyof RoomBandOff, index: number) => void;
  setAllRoomBandsOn: () => void;
  setRoomTargetPreset: (target: RoomTargetModel) => void;
  /** Szobacél teljes paraméterkészletének átadása a méréshez egyetlen `measurement_recompute` üzenetben (J4b). */
  applyRoomTargetParams: (params: {
    target: RoomTargetModel;
    bassDb: number;
    trebleDb: number;
    kneeHz: number;
  }) => boolean;
  updateRoomTune: (
    patch: Partial<Pick<RoomCorrectionState, "bassDb" | "trebleDb" | "kneeHz" | "smoothing" | "headroomDb">>,
    recompute?: boolean
  ) => void;
  /** `smoothing`: a mentett fájl `correction_smoothing` mezője (ha érvényes), a felirat ebből mondja a simítást. */
  loadSavedMeasurement: (
    data: MeasurementResultMessage,
    eqMode?: RoomEqMode,
    smoothing?: unknown,
    filtersOff?: unknown
  ) => void;
  applyRoomCorrection: (preampDb: number) => void;
  /** Részletes korrekció: a tárba mentett szűrőfájl a Convolverbe, semleges beállítással; a visszavonás mindent visszaad. */
  applyRoomDetailed: (ir: AppliedDetailed) => Promise<boolean>;
  /**
   * U3: a finomító kör javaslatának alkalmazása (`refine_bands*` változatlanul, a mode / slope / width is). Az
   * előerősítés a motoré és a „Tartalék” képlet kisebbike (D3); a késleltetés és a polaritás a felhasználó mostani
   * értéke (G6). `false`: nincs alkalmazható javaslat (nem küld semmit).
   */
  applyRoomRefine: () => boolean;
  toggleRoomAbCompare: () => void;
  /** D4: körönként lép vissza (a legutóbbi finomító kör előtti láncra), utána a korrekció előtti állapotra. */
  undoRoomCorrection: () => void;
  // R0
  setRoomReverbMode: (on: boolean) => void;
  setRoomSweepSec: (sec: RoomSweepSec) => void;
  /** IR-művelet egy pont egy csatornáján: mentés a konvolver-tárba, betöltés a konvolverbe, szöveg- vagy WAV-export */
  /** R3a: `variant: "min_phase"` – a minimálfázisú változat (csak mentés, betöltés, WAV; caps „room_phase”) */
  runMeasurementIrOp: (
    pointId: number,
    channel: MeasurementIrChannel,
    op: RoomIrOp,
    pointNo?: number,
    variant?: MeasurementIrVariant
  ) => void;
  /**
   * R1: elemzés kérése a pont megtartott IR-jéből (`analysis_request`); az eredmény a `room.analysis`-ba kerül.
   * R3a: `opts.windowMs` (fázisfajták) és `opts.cycles` (fdw).
   */
  requestRoomAnalysis: (
    pointId: number,
    channel: MeasurementIrChannel,
    kind: AnalysisKind,
    bands?: AnalysisBands,
    opts?: AnalysisOptions
  ) => void;
  /**
   * F3: a megadott kulcsú, hibás elemzések törlése, hogy az automatikus elemzés sorban újrakérje őket („Újra”).
   * Függő vagy kész bejegyzéshez nem nyúl.
   */
  forgetFailedAnalyses: (keys: readonly string[]) => void;
  /**
   * B2a: a közös többletfázis kérése (`analysis_request`, `kind: "excess_common"`) a megadott pontokból, 50 Hz-től
   * `bandHiHz`-ig, 6 ciklussal. Csak a pontlista IR-es pontjai számítanak (az ellenőrző pontok nem); 3 alatt nincs kérés,
   * és a motor képessége nélkül sem. Függő vagy kész bejegyzésnél nem küld újra; hibás bejegyzésnél újrapróbál („Újra”),
   * ezért a nézet csak akkor kérjen magától, ha még nincs bejegyzés.
   */
  requestExcessCommon: (
    channel: MeasurementIrChannel,
    pointIds: readonly number[],
    bandHiHz?: number
  ) => ExcessCommonRequestOutcome;

  // Burn-in akciók
  setBurnInDuration: (min: number) => void;
  startBurnIn: () => Promise<void>;
  stopBurnIn: () => void;
  finishBurnIn: (completed: boolean) => void;
  recoverInterruptedBurnIn: () => void;
}

/**
 * N8: a felület célgörbe-állítása úton van a motorhoz. Amíg az eredmény `tune` mezője nem ezt adja vissza, a motor
 * régebbi értéke nem írja felül a csúszkákat (különben húzás közben visszaugranának).
 */
let tuneInFlight = false;

/** N8: a motor `tune` mezője a csúszkák értékeként; hiányzó vagy a felületen nem választható érték kimarad. */
function tunePatch(
  tune: MeasurementResultMessage["tune"]
): Partial<Pick<RoomCorrectionState, "target" | "bassDb" | "trebleDb" | "kneeHz" | "smoothing">> {
  if (!tune) return {};
  const num = (v: unknown): v is number => typeof v === "number" && Number.isFinite(v);
  const s = tune.smoothing;
  return {
    ...(tune.target === "room_balanced" || tune.target === "room_warm" || tune.target === "flat" || tune.target === "room_preserve"
      ? { target: tune.target }
      : {}),
    ...(num(tune.target_bass_db) ? { bassDb: tune.target_bass_db } : {}),
    ...(num(tune.target_treble_db) ? { trebleDb: tune.target_treble_db } : {}),
    ...(num(tune.target_knee_hz) ? { kneeHz: tune.target_knee_hz } : {}),
    ...(s === "var" || s === 1 || s === 3 || s === 6 || s === 12 ? { smoothing: s } : {}),
  };
}

/** N8: a csúszkák a motor állását mutatják-e (a motor két tizedesre kerekítve küldi). */
function tuneMatches(r: RoomCorrectionState, patch: ReturnType<typeof tunePatch>): boolean {
  return (Object.keys(patch) as Array<keyof typeof patch>).every((k) => {
    const a = r[k];
    const b = patch[k];
    return typeof a === "number" && typeof b === "number" ? Math.abs(a - b) < 0.006 : a === b;
  });
}

/** A `tune` tartalmaz-e a célgörbét érintő mezőt (a simítás nem a célgörbe része). */
function tuneHasTarget(patch: ReturnType<typeof tunePatch>): boolean {
  return (
    patch.target !== undefined ||
    patch.bassDb !== undefined ||
    patch.trebleDb !== undefined ||
    patch.kneeHz !== undefined
  );
}

/** A kapott `tune` célgörbe-mezői eltérnek-e a tároló jelenlegi célgörbéjétől. */
function tuneChangesTarget(r: RoomCorrectionState, patch: ReturnType<typeof tunePatch>): boolean {
  const { smoothing: _s, ...targetOnly } = patch;
  return !tuneMatches(r, targetOnly);
}

/** N8: törlési kérés ment ki, és a motor még nem válaszolt rá (az elutasítás ebből ismerhető fel). */
let deletePending = false;

/** A mérési állapot, ha a motorban nem maradt pont (saját vagy más ablakból kért törlés). A motor az ellenőrző pontokat
 *  és a köröket is törli. */
const NO_MEASUREMENT = {
  pointCount: 0,
  points: [],
  result: null,
  bandOff: ROOM_BANDS_ALL_ON,
  appliedBandOff: ROOM_BANDS_ALL_ON,
  resultAt: null,
  lrPolarityCheck: null,
  measureDone: null,
  appendNextPoint: false,
  loadedFromFile: false,
  saveState: null,
  pointsSyncing: false,
  verifyDone: null,
  verifyChannel: null,
  verifySumIds: null,
  refineAppliedRound: null,
  irSaved: {},
  irError: null,
  irDroppedPointId: null,
  analysis: {},
  excessCommon: {},
} satisfies Partial<RoomCorrectionState>;

/** N8: ugyanazok a pontok-e (az ismeretlen idejű eredménynél ettől függ, hogy a korábbi idő érvényes-e még). */
function samePoints(a: readonly MeasurementPointSummary[], b: readonly MeasurementPointSummary[]): boolean {
  return a.length === b.length && a.every((p, i) => p.id === b[i]!.id && p.snr_db === b[i]!.snr_db);
}

/**
 * A tárolóban lévő eredmény a motor mostani mérése-e: az új eredmény minden pontja az eddigi mérésé. Csatlakozáskor a
 * motor egy másik mérést is visszaadhat. A fájlból betöltött mérés nem a motoré, akkor sem, ha a pontjai véletlenül
 * egyeznek; annak a kiválasztása a motor javaslatára nem vihető át.
 */
function isEngineMeasurement(r: RoomCorrectionState, points: readonly MeasurementPointSummary[]): boolean {
  return r.result !== null && !r.loadedFromFile && pointsFromMeasurement(points, r.points);
}

/** A kikapcsolt szűrők megőrzése a motor méréséhez; a fájlból betöltött mérésé a fájlban van. */
function persistRoomFilters(r: RoomCorrectionState): void {
  if (r.result && !r.loadedFromFile) saveRoomFilters(r.result, r);
}

function sendMeasurementRecompute(r: RoomCorrectionState): void {
  tuneInFlight = true;
  sendEngineMessage({
    type: "measurement_recompute",
    target: r.target,
    target_bass_db: r.bassDb,
    target_treble_db: r.trebleDb,
    target_knee_hz: r.kneeHz,
    smoothing: r.smoothing,
  });
}

function restoreBurnModules(saved: Partial<Record<DspModuleId, boolean>>): void {
  const dsp = useDspStore.getState();
  for (const mod of BURN_IN_MODULES) {
    if (saved[mod] === true) {
      withoutChainAutosave(() => dsp.setModuleEnabled(mod, true));
    }
  }
  try {
    localStorage.removeItem(BURN_IN_SAVED_KEY);
  } catch {
    // Figyelmen kívül hagyható
  }
}

/** Fajtánként ennyi beállított tartomány képe marad meg (egy kép 30 000 cella); a „Mély” és a „Teljes” közti váltás így azonnali. */
const RANGED_KEEP = 6;

/** A fajta legrégebbi, sávra kért képei nélkül: az állítható tartomány miatt különben minden beállítás képe megmaradna. */
function withoutOldRanges(analysis: Record<string, RoomAnalysisEntry>, kind: AnalysisKind, keep: string): Record<string, RoomAnalysisEntry> {
  const old = Object.entries(analysis)
    .filter(([k, e]) => k !== keep && k.includes(`:${kind}-b`) && e.status !== "pending")
    .sort(([, a], [, b]) => (b.at ?? 0) - (a.at ?? 0))
    .slice(RANGED_KEEP - 1);
  if (old.length === 0) return analysis;
  const next = { ...analysis };
  for (const [k] of old) delete next[k];
  return next;
}

export const useToolsStore = create<ToolsState>((set, get) => ({
  autoProfile: readAutoProfileStorage(),
  autoKept: null,
  clearAutoKept: () => set({ autoKept: null }),
  room: DEFAULT_ROOM,
  burnIn: {
    running: false,
    stopping: false,
    durationMin: 10,
    elapsedSec: 0,
    totalSec: 600,
    done: false,
    error: null,
    savedModules: null,
  },

  ingestServerMessage: (msg) => {
    if (msg.type === "state") {
      // Első állapot-érkezéskor ellenőrizzük, megszakadt-e korábbi burn-in futás (F-068)
      if (!burnRecoveredOnce) {
        burnRecoveredOnce = true;
        get().recoverInterruptedBurnIn();
      }
      return;
    }

    if (msg.type === "ir_stored") {
      const m = msg as IrStoredMessage;
      const fn = pendingIrResolvers.get(m.id);
      if (fn) {
        pendingIrResolvers.delete(m.id);
        fn(Boolean(m.ok));
      }
      return;
    }

    if (msg.type === "auto_profile_config") {
      const next = normAutoProfileConfig(msg as AutoProfileConfigMessage);
      writeAutoProfileStorage(next);
      set({ autoProfile: next });
      if (autoProfileSavePending) {
        autoProfileSavePending = false;
        const lang = useAppStore.getState().lang;
        useSystemStore
          .getState()
          .showToast(translate(lang, "lib.saved", { name: translate(lang, "profile.autoSwitch") }), "ok");
      }
      return;
    }

    // A motor elutasította a mentést (távoli, nem admin kliens): a figyelmeztetést a systemStore mutatja
    if (msg.type === "error" && (msg as { error?: string }).error === "remote") {
      autoProfileSavePending = false;
    }

    if (msg.type === "auto_profile_switched") {
      const m = msg as AutoProfileSwitchedMessage;
      if (m.profile) {
        // Az új motor maga tölti be a profilt, és előtte "sync" állapotot küld: ott már ez az aktív profil, így nincs
        // második betöltés. A régi (nem betöltő) motornál a felület tölti be.
        if (useDspStore.getState().presetsDoc.active !== m.profile) {
          useDspStore.getState().selectPreset(m.profile);
        }
        // A nem mentett hangzásból profil lett: az ablak kérdezi meg, maradjon-e; külön üzenet ilyenkor nem kell
        if (m.kept) set({ autoKept: { kept: m.kept, profile: m.profile } });
        else {
          const lang = useAppStore.getState().lang;
          useSystemStore
            .getState()
            .showToast(`${translate(lang, "profile.autoSwitch")}: ${m.profile}`, "info");
        }
      }
      return;
    }

    if (msg.type === "audio_devices") {
      const m = msg as AudioDevicesMessage;
      const inputs = Array.isArray(m.inputs) ? m.inputs : [];
      set((prev) => {
        const r = prev.room;
        let selectedMicId = r.selectedMicId;
        let micAutoSelected = r.micAutoSelected;
        const busy = r.levelCheckRunning || r.sweepRunning;
        if (!busy) {
          const rec = recommendedRemote(inputs);
          if (!r.micUserChose && selectedMicId === "default" && rec) {
            // K2: az ajánlott telefonos mikrofon előre kiválasztva – csak amíg a felhasználó maga nem választott
            selectedMicId = rec.id;
            micAutoSelected = true;
          } else if (micAutoSelected && !findInput(inputs, selectedMicId)) {
            // A magától kiválasztott telefonos mikrofon eltűnt (a telefon lecsatlakozott): vissza az alapértelmezettre
            selectedMicId = "default";
            micAutoSelected = false;
          }
        }
        const changed = selectedMicId !== r.selectedMicId;
        // K12: a jelen lévő kiválasztott mikrofon nevét megjegyezzük (a korábban, név nélkül tárolt választásét is)
        const picked = selectedMicId === "default" ? null : findInput(inputs, selectedMicId);
        const seen = picked ? lastSeenMic(picked) : null;
        if (seen) writeRoomMicName(seen);
        return {
          room: {
            ...r,
            devicesAvailable: m.available !== false,
            inputs,
            selectedMicId,
            micAutoSelected,
            micLastSeen: seen ?? r.micLastSeen,
            ...(changed ? { cal: readMicCalStorage(selectedMicId), calError: null } : {}),
          },
        };
      });
      return;
    }

    if (msg.type === "level_check_started") {
      set((prev) => ({
        room: {
          ...prev.room,
          levelCheckRunning: true,
          micAgcWarning: false,
          micRaw: null,
          micFx: null,
          measureError: null,
        },
      }));
      return;
    }

    if (msg.type === "mic_level") {
      const m = msg as MicLevelMessage;
      set((prev) => ({
        room: {
          ...prev.room,
          micPeakDb: typeof m.peak_db === "number" ? m.peak_db : prev.room.micPeakDb,
          micHoldDb: typeof m.hold_db === "number" ? m.hold_db : m.peak_db,
          micAgcWarning: prev.room.micAgcWarning || Boolean(m.agc_warning),
          remoteLevel: m.remote_mic === true,
          // S3: a tényleges állapot (hiányzó mezőnél – nem Windows, telefon, régi motor – nincs kijelzés)
          micRaw: m.mic_raw ?? null,
          micFx: m.mic_raw && m.mic_raw !== "active" ? (m.mic_fx ?? "unknown") : null,
        },
      }));
      return;
    }

    if (msg.type === "mic_level_done") {
      set((prev) => ({
        room: { ...prev.room, levelCheckRunning: false },
      }));
      return;
    }

    if (msg.type === "measurement_started") {
      // J2: a motor a mérés elején előbb a mikrofont indítja (Windowson legfeljebb 10 s); az első
      // `measurement_progress` („sweep_playback”) csak utána jön. Addig a felület „Mikrofon indítása…”-t ír.
      set((prev) => ({
        room: {
          ...prev.room,
          sweepRunning: true,
          sweepProgress: 0,
          sweepStepId: "mic_start",
          measureError: null,
        },
      }));
      return;
    }

    if (msg.type === "measurement_progress") {
      const m = msg as MeasurementProgressMessage;
      set((prev) => ({
        room: {
          ...prev.room,
          sweepRunning: true,
          sweepProgress: Math.max(0, Math.min(1, Number(m.progress) || 0)),
          sweepStepId: m.step_id || prev.room.sweepStepId,
        },
      }));
      return;
    }

    if (msg.type === "measurement_result") {
      const m = msg as MeasurementResultMessage;
      const wasSyncing = syncPending;
      clearSyncTimer();
      deletePending = false;
      // Friss (nem újraszámolt) mérésnél az IR-ek újak, így az egyszeri IR_NOT_FOUND őr alaphelyzetbe áll.
      if (!m.recomputed) irResyncedPoints.clear();
      // L4: az összeg-mérés eredménye a nyers pontoké is (újraszámolva): a tárolt eredmény a nyers pontok csatornáját
      // őrzi (a bal / jobb görbék és a külön EQ ettől függ); az összeg-görbét a Basszus-összhang tárolója veszi át
      const sumResult = m.channel === "sum";
      const prevSmoothing = get().room.smoothing;
      // N8: a csúszkák a motor célgörbéjét mutatják (az összeg-mérés saját, 1/6 oktávos simítása nem a felhasználóé)
      const tune = sumResult ? {} : tunePatch(m.tune);
      if (tuneInFlight && m.tune && tuneMatches(get().room, tune)) tuneInFlight = false;
      const adoptTune = tuneInFlight || recomputeTimer !== null ? {} : tune;
      // Kikapcsolt szűrők: új mérésnél minden be; újraszámolásnál és ellenőrzésnél (a nyers javaslat ugyanaz) marad.
      // Ha a tárolóban nem a motor mérése van (indulás, fájlból betöltött mérés), a megőrzött kiválasztás dönt.
      const freshRaw = !m.recomputed && m.verify !== true;
      const before = get().room;
      const known = !freshRaw && isEngineMeasurement(before, Array.isArray(m.points) ? m.points : []);
      const kept = freshRaw || known ? null : loadRoomFilters(m);
      // Telefonos ellenőrző mérés nem számít visszamérésnek
      if (m.verify === true && m.remote_mic !== true) useLrAlignStore.getState().noteVerify(pointLr(m.points?.[0]), m.verify_points ?? []);
      const carry = (off: RoomBandOff) => carryRoomBandOff(before.result, m, off);
      const filters = known
        ? { bandOff: carry(before.bandOff), appliedBandOff: carry(before.appliedBandOff) }
        : { bandOff: kept?.bandOff ?? ROOM_BANDS_ALL_ON, appliedBandOff: kept?.appliedBandOff ?? ROOM_BANDS_ALL_ON };
      set((prev) => {
        // K2: a tárbeli kalibráció fájlneve (a motor adja) elsőbbséget élvez a böngészőben tárolt tartalékkal szemben
        // N8: lemezről visszatöltött mérésnél a böngésző mostani kalibrációja nem a mérésé, ezért az nem tartalék
        const calFile = m.cal_file ?? (m.restored === true ? null : (prev.room.cal?.fileName ?? null));
        const channel = sumResult ? (prev.room.result?.channel ?? "both") : m.channel;
        const enriched: MeasurementResultMessage = { ...withoutPhoneCorrection(m), channel, cal_file: calFile };
        // S5-2: ellenőrző eredményben a polaritás-mezők az ellenőrző pontéi; a tárolt eredmény a nyers mérését őrzi
        const verifyLr = m.verify === true ? lrBassFields(m) : null;
        if (m.verify === true) {
          const raw = prev.room.result;
          enriched.lr_bass_j_normal = raw?.lr_bass_j_normal;
          enriched.lr_bass_j_inverted = raw?.lr_bass_j_inverted;
          enriched.lr_polarity_level = raw?.lr_polarity_level;
          enriched.lr_bass_band_hz = raw?.lr_bass_band_hz;
        }
        const eo = useDspStore.getState().engineOutstage;
        const swapped = eo !== null && eo.on && eo.invertL !== eo.invertR;
        const hasSplit =
          channel === "both" &&
          Array.isArray(m.bands_left) &&
          Array.isArray(m.bands_right);
        const points = Array.isArray(m.points) ? m.points : [];
        const last = points[points.length - 1];
        // J1: a listából eltűnt vagy IR nélküli pontok gyorsítótárazott elemzése kikerül.
        // U3: az ellenőrző eredmény `points` listája a nyers pontoké (újraszámolva), így az elemzéseik megmaradnak.
        const analysis = pruneAnalysisForPoints(prev.room.analysis, points);
        // B2a: a közös többletfázis is, ha a kérés valamelyik pontja eltűnt vagy IR nélküli lett
        const excessCommon = pruneExcessForPoints(prev.room.excessCommon, points);
        // U3: friss ellenőrző mérés (`verify: true`; az újraszámolás a `verify_*` mezőket e nélkül küldi)
        const isVerify = m.verify === true;
        const vpts = Array.isArray(m.verify_points) ? m.verify_points : [];
        const lastV = vpts[vpts.length - 1];
        const hasVerifyPoints = (m.verify_point_count ?? vpts.length) > 0;
        // N8: a mérés valódi ideje. Ha a motor nem küldi, csak a most készült mérésé ismert; újraszámolásnál a
        // korábban megjegyzett idő marad, ha a pontok ugyanazok (csatlakozáskor kapott régi mérésnél nincs idő).
        const freshMeasurement = !m.recomputed || isVerify;
        const resultAt =
          resultMeasuredAt(m) ??
          (freshMeasurement ? Date.now() : samePoints(prev.room.points, points) ? prev.room.resultAt : null);
        // Ha a motor `tune` mezőjéből érkezett a cél (visszatöltés, szinkron vagy más beállítás), azt nem írjuk felül
        const targetAuto =
          tuneHasTarget(adoptTune) && (m.restored === true || wasSyncing || tuneChangesTarget(prev.room, adoptTune))
            ? false
            : prev.room.targetAuto;
        return {
          room: {
            ...prev.room,
            ...adoptTune,
            targetAuto,
            saveState: m.save_state ?? null,
            sweepRunning: false,
            sweepProgress: m.recomputed && !isVerify ? prev.room.sweepProgress : 1,
            verifyRunning: false,
            verifyChannel: hasVerifyPoints ? prev.room.verifyChannel : null,
            // L4: friss ellenőrzésnél az összeg-mérés pontjai (más ellenőrzésnél null); újraszámolásnál marad
            verifySumIds: isVerify
              ? sumResult
                ? vpts.map((p) => p.id)
                : null
              : hasVerifyPoints
                ? prev.room.verifySumIds
                : null,
            // G3: a „Kész” sor az ellenőrző pontra (a nyers `measureDone` újraszámolt eredménynél nem áll be)
            verifyDone:
              isVerify && lastV
                ? { pointId: lastV.id, no: vpts.length, snr: lastV.snr_db }
                : hasVerifyPoints
                  ? prev.room.verifyDone
                  : null,
            // Új ellenőrzés: a javaslat új; az előző alkalmazás jelzése már nem erre vonatkozik
            refineAppliedRound: isVerify ? null : prev.room.refineAppliedRound,
            // U3b: ellenőrző módban a pont törlése utáni újraszámolás nem állítja vissza a hozzáfűzést (a következő
            // ellenőrző pont a mostani körhöz adódik; `false`-nál a motor a kör pontjait cserélné)
            appendNextPoint: m.recomputed && !isVerify && prev.room.verifyMode ? prev.room.appendNextPoint : false,
            measureError: null,
            pointsSyncing: false,
            loadedFromFile: false,
            pointCount: m.point_count ?? m.points?.length ?? 1,
            points,
            result: enriched,
            ...filters,
            resultAt,
            lrPolarityCheck: verifyLr
              ? { ...verifyLr, swapped }
              : hasVerifyPoints
                ? prev.room.lrPolarityCheck
                : null,
            eqMode: hasSplit ? prev.room.eqMode : "common",
            analysis,
            excessCommon,
            // F3: a dialógus a 3. lépésen marad, és a „Kész” sor a most felvett pontot mutatja
            measureDone:
              !m.recomputed && last
                ? { pointId: last.id, no: points.length, snr: last.snr_db }
                : prev.room.measureDone,
            irDroppedPointId:
              typeof m.ir_dropped_point_id === "number" && m.ir_dropped_point_id > 0
                ? m.ir_dropped_point_id
                : m.recomputed
                  ? prev.room.irDroppedPointId
                  : null,
          },
        };
      });
      writeVerifySumIds(get().room.verifySumIds);
      // Ahol eddig is minden be volt kapcsolva, az újraszámolás nem ír: egy másik ablak kiválasztása így megmarad
      if (freshRaw || kept || (known && (roomAnyOff(before.bandOff) || roomAnyOff(before.appliedBandOff))))
        persistRoomFilters(get().room);
      // L4: az összeg-mérés 1/6 oktávos simítással ment; a felhasználó simítása újraszámolással áll vissza
      if (sumResult && prevSmoothing !== 6) sendMeasurementRecompute(get().room);
      return;
    }

    if (msg.type === "measurement_points_updated") {
      const m = msg as MeasurementPointsUpdatedMessage;
      clearSyncTimer();
      deletePending = false;
      if ((m.point_count ?? 0) === 0) {
        clearRoomFilters();
        // N8: a motor minden ablaknak elküldi, ha elfogyott a pont (akár másik ablakból törölték). A fájlból betöltött
        // mérés nem a motoré, az marad.
        if (get().room.loadedFromFile) {
          set((prev) => ({ room: { ...prev.room, pointsSyncing: false } }));
          return;
        }
        dropAllAnalysisReqs();
        irResyncedPoints.clear();
        set((prev) => ({ room: { ...prev.room, ...NO_MEASUREMENT } }));
        writeVerifySumIds(null);
        return;
      }
      set((prev) => {
        const points = Array.isArray(m.points) ? m.points : [];
        // A törölt vagy IR nélküli pontok elemzései eltűnnek (a megmaradó, IR-es pontoké érvényes).
        const analysis = pruneAnalysisForPoints(prev.room.analysis, points);
        const excessCommon = pruneExcessForPoints(prev.room.excessCommon, points);
        return {
          room: {
            ...prev.room,
            pointsSyncing: false,
            pointCount: m.point_count ?? 0,
            points,
            saveState: null,
            analysis,
            excessCommon,
          },
        };
      });
      return;
    }

    if (msg.type === "measurement_stopped") {
      set((prev) => ({
        room: {
          ...prev.room,
          levelCheckRunning: false,
          sweepRunning: false,
          verifyRunning: false,
        },
      }));
      return;
    }

    // Részletes korrekció: a két szűrőfájl mentése a detailedStore dolga (abból nem készül profil)
    if (
      (msg.type === "measurement_ir_saved" || msg.type === "measurement_error") &&
      ["detailed", "simple"].includes(String((msg as { variant?: unknown }).variant ?? ""))
    )
      return;

    if (msg.type === "measurement_ir_saved") {
      const m = msg as MeasurementIrSavedMessage;
      const variant = m.variant === "min_phase" ? m.variant : undefined;
      const key = measIrKey(m.point_id, m.channel, variant);
      const name = pendingIrName.get(key) ?? `aqmeas-${m.point_id}-${m.channel}${variant ? "-minphase" : ""}`;
      pendingIrName.delete(key);
      const profile = useDspStore.getState().registerIrProfile({
        id: m.id,
        name,
        sr: m.sr,
        ch: 1,
        frames: m.frames,
      });
      const load = pendingIrLoad.delete(key);
      if (load) loadIrProfileIntoConvolver(profile);
      endIrBusy(set);
      set((prev) => ({
        room: { ...prev.room, irError: null, irSaved: { ...prev.room.irSaved, [key]: profile } },
      }));
      const lang = useAppStore.getState().lang;
      useSystemStore
        .getState()
        .showToast(translate(lang, load ? "room.ir.loadedToast" : "room.ir.savedToast", { name: profile }), "ok");
      return;
    }

    if (msg.type === "measurement_response") {
      const m = msg as MeasurementResponseMessage;
      endIrBusy(set);
      const lang = useAppStore.getState().lang;
      const header = [
        withoutBidiMarks(
          translate(lang, "room.ir.txtHeader", {
            point: m.point_id,
            channel: translate(lang, `room.ir.ch.${m.channel}`),
          })
        ),
        `Delay ${Number(m.delay_ms).toFixed(3)} ms, SR ${m.sr} Hz`,
        "Freq(Hz) SPL(dB) Phase(degrees)",
      ];
      triggerTextDownload(`${measExportStem(m.point_id, m.channel)}.txt`, buildResponseText(m, header));
      return;
    }

    // B2a: a közös többletfázis válasza és hibája (nem ponthoz kötött, saját tárolóhely)
    if (msg.type === "analysis_result" && (msg as { kind?: string }).kind === "excess_common") {
      const m = msg as AnalysisExcessCommonResult;
      const key = m.req ? excessReqs.get(m.req) : undefined;
      if (!key) return; // nem ennek a felületnek a kérése, vagy már elavult (pl. közben törölt pont)
      forgetExcessReq(m.req!);
      set((prev) => {
        const e = prev.room.excessCommon[key];
        if (!e || e.req !== m.req) return prev;
        return {
          room: {
            ...prev.room,
            excessCommon: {
              ...prev.room.excessCommon,
              [key]: { ...e, status: "ok", result: m, error: null, at: Date.now() },
            },
          },
        };
      });
      return;
    }

    if (
      msg.type === "measurement_error" &&
      ((msg as MeasurementErrorMessage).step_id === "analysis_excess_common" ||
        (msg as MeasurementErrorMessage).kind === "excess_common")
    ) {
      const m = msg as MeasurementErrorMessage;
      const code = m.error || "ERROR";
      set((prev) => {
        const next = { ...prev.room.excessCommon };
        let changed = false;
        for (const [k, e] of Object.entries(next)) {
          // `req`-rel a párja; `req` nélkül a csatorna függő kérései kapják (pl. jogosultság)
          const match = m.req
            ? e.req === m.req && excessReqs.get(m.req) === k
            : e.status === "pending" && (!m.channel || e.request.channel === m.channel);
          if (!match) continue;
          forgetExcessReq(e.req);
          next[k] = { ...e, status: "error", error: code };
          changed = true;
        }
        return changed ? { room: { ...prev.room, excessCommon: next } } : prev;
      });
      return;
    }

    if (msg.type === "analysis_result") {
      const m = msg as AnalysisResultMessage;
      const key = m.req ? analysisReqs.get(m.req) : undefined;
      if (!key) return; // nem ennek a felületnek a kérése (vagy már elvetettük)
      forgetAnalysisReq(m.req!);
      set((prev) => ({
        room: {
          ...prev.room,
          analysis: {
            ...prev.room.analysis,
            [key]: { req: m.req!, status: "ok", result: m, error: null, at: Date.now() },
          },
        },
      }));
      return;
    }

    if (
      msg.type === "measurement_error" &&
      String((msg as MeasurementErrorMessage).step_id ?? "").startsWith("analysis_")
    ) {
      // Az elemzés hibája nem a mérés hibája: a mérés eredménye megmarad, a hiba az elemzés mellett jelenik meg.
      const m = msg as MeasurementErrorMessage;
      if (m.step_id === "analysis_detailed_correction") return; // detailedStore
      const code = m.error || "ERROR";
      if (m.req) {
        const key = analysisReqs.get(m.req);
        if (!key) return;
        forgetAnalysisReq(m.req);
        if (code === "SUPERSEDED") {
          // Nem hiba: egy újabb vízesés-kérés (másik tartomány) váltotta le. A bejegyzés törlődik, így ha a nézet erre a
          // tartományra visszatér, magától újrakéri; a korábbi eredménye, ha volt, megmarad.
          set((prev) => {
            const next = { ...prev.room.analysis };
            const e = next[key];
            if (e?.result) next[key] = { ...e, status: "ok", error: null };
            else delete next[key];
            return { room: { ...prev.room, analysis: next } };
          });
          return;
        }
        set((prev) => ({
          room: {
            ...prev.room,
            analysis: { ...prev.room.analysis, [key]: { req: m.req!, status: "error", result: null, error: code } },
          },
        }));
        if (code === "IR_NOT_FOUND") {
          // J1: a motor közben újraindulhatott vagy elveszíthette az IR-t; pontonként legfeljebb egyszer újraszinkronizálunk.
          const pointId = Number(m.point_id) || Number(key.split(":")[0]) || 0;
          if (pointId > 0 && !irResyncedPoints.has(pointId)) {
            irResyncedPoints.add(pointId);
            if (!syncPending) get().syncMeasurementPoints({ keepCache: true });
          }
        }
        return;
      }
      // A motor `req` nélkül is küldhet hibát (pl. jogosultság): ilyenkor a pont/csatorna/fajta egyező, függő kérései kapják.
      const prefix = `${Number(m.point_id) || 0}:${m.channel ?? ""}:${m.kind ?? ""}`;
      let matched = false;
      set((prev) => {
        const next = { ...prev.room.analysis };
        for (const [k, e] of Object.entries(next)) {
          if (e.status === "pending" && k.startsWith(prefix)) {
            forgetAnalysisReq(e.req);
            next[k] = { req: e.req, status: "error", result: null, error: code };
            matched = true;
          }
        }
        return { room: { ...prev.room, analysis: next } };
      });
      if (matched && code === "IR_NOT_FOUND") {
        const pointId = Number(m.point_id) || 0;
        if (pointId > 0 && !irResyncedPoints.has(pointId)) {
          irResyncedPoints.add(pointId);
          if (!syncPending) get().syncMeasurementPoints({ keepCache: true });
        }
      }
      return;
    }

    if (msg.type === "measurement_error" && String((msg as MeasurementErrorMessage).step_id ?? "").startsWith("ir_")) {
      // Az IR-műveletek hibája nem a mérés hibája: a mérés eredménye megmarad, csak a gomb mellett jelenik meg.
      const m = msg as MeasurementErrorMessage;
      const key = measIrKey(
        Number(m.point_id) || 0,
        (m.channel ?? "mono") as MeasurementIrChannel,
        m.variant === "min_phase" ? "min_phase" : undefined
      );
      pendingIrLoad.delete(key);
      pendingIrName.delete(key);
      pendingIrWav.delete(key);
      endIrBusy(set);
      set((prev) => ({ room: { ...prev.room, irError: { key, code: m.error || "ERROR" } } }));
      return;
    }

    if (msg.type === "measurement_error") {
      const m = msg as MeasurementErrorMessage;
      if (syncPending && m.step_id === "analysis") {
        // F3 / J1: a pontlista-szinkron válasza („nincs pont” / foglalt): nem mérési hiba.
        clearSyncTimer();
        tuneInFlight = false;
        if (m.error === "NO_POINTS") {
          // A motorban nincs pont: a meglévő pontok IR nélküliek, a gyorsítótár ürül, a frekvenciamenet megmarad.
          dropAllAnalysisReqs();
          set((prev) => ({
            room: {
              ...prev.room,
              pointsSyncing: false,
              points: prev.room.points.map((p) => (p.has_ir ? { ...p, has_ir: false } : p)),
              analysis: {},
              excessCommon: {},
              irDroppedPointId: null,
              // N8: sérült vagy újabb verziójú mentés, illetve sikertelen törlés: pont nincs, de a felület szól róla
              saveState: m.save_state ?? null,
            },
          }));
        } else {
          set((prev) => (prev.room.pointsSyncing ? { room: { ...prev.room, pointsSyncing: false } } : prev));
        }
        return;
      }
      const code = m.error || m.message || "ERROR";
      tuneInFlight = false;
      if (deletePending && code === "UNAUTHORIZED") {
        // N8: a motor nem engedte a törlést (pl. közben visszavont jog): nem mérési hiba. A pontok a motorban
        // megvannak, ezért a felület újra lekéri őket.
        deletePending = false;
        useSystemStore.getState().showToast(translate(useAppStore.getState().lang, "meas.deleteDenied"), "error");
        get().syncMeasurementPoints();
        return;
      }
      deletePending = false;
      set((prev) => ({
        room: {
          ...prev.room,
          levelCheckRunning: false,
          sweepRunning: false,
          verifyRunning: false,
          measureError: code,
          measureErrorMessage: typeof m.message === "string" && m.message ? m.message : null,
        },
      }));
      // J2: mikrofonhiba után a lista újra lekérve (kihúzott, újracsatlakozott vagy új alapértelmezett eszköz). Másik
      // mikrofonra a felület nem vált magától: a választást a felhasználóra bízza (RoomCorrectionDialog).
      if (code.startsWith("MIC_")) sendEngineMessage({ type: "list_audio_devices" });
      return;
    }

    if (msg.type === "measurement_applied") {
      set((prev) => ({
        room: { ...prev.room, applied: true, abOriginal: false },
      }));
    }
  },

  saveAutoProfileConfig: (cfg, opts) => {
    autoProfileSavePending = Boolean(opts?.confirm);
    writeAutoProfileStorage(cfg);
    set({ autoProfile: cfg });
    sendEngineMessage({ type: "set_auto_profile_config", config: cfg });
  },

  syncAutoProfileToEngine: () => {
    const cfg = get().autoProfile;
    sendEngineMessage({ type: "set_auto_profile_config", config: cfg });
  },

  assignProfileToDevice: (sink, profile) => {
    const cfg = get().autoProfile;
    const devices = { ...cfg.devices };
    for (const k of deviceProfileKeys(sink, useAppStore.getState().enginePlatform ?? "")) {
      if (profile) devices[k] = profile;
      else delete devices[k];
    }
    // A hozzárendelés értelme az automatikus betöltés: hozzárendeléskor a váltó bekapcsol
    get().saveAutoProfileConfig({ ...cfg, enabled: profile ? true : cfg.enabled, devices });
  },

  renameProfileInAutoProfile: (oldName, newName) => {
    if (!oldName || !newName || oldName === newName) return;
    const cfg = get().autoProfile;
    let changed = false;
    const mappings = { ...cfg.mappings };
    for (const k of ["headphones", "speakers", "usb_dac", "bluetooth"] as const) {
      if (mappings[k] === oldName) {
        mappings[k] = newName;
        changed = true;
      }
    }
    const devices: Record<string, string> = {};
    for (const [sinkKey, profName] of Object.entries(cfg.devices)) {
      if (profName === oldName) {
        devices[sinkKey] = newName;
        changed = true;
      } else {
        devices[sinkKey] = profName;
      }
    }
    if (changed) {
      get().saveAutoProfileConfig({ ...cfg, mappings, devices });
    }
  },

  setRoomStep: (step) => {
    const cur = get().room;
    if (cur.levelCheckRunning && step !== 2) {
      sendEngineMessage({ type: "stop_level_check" });
    }
    set((prev) => ({
      room: {
        ...prev.room,
        step,
        levelCheckRunning: step === 2 ? prev.room.levelCheckRunning : false,
        measureDone: null,
      },
    }));
  },

  syncMeasurementPoints: (opts) => {
    const keepCache = Boolean(opts?.keepCache);
    syncSet = set;
    clearSyncTimer();
    if (!keepCache) {
      // J1: minden (újra)csatlakozáskor törlődik a gyorsítótár és a függő elemzési kérések (újraindulás utáni hozzáfűzés ellen).
      dropAllAnalysisReqs();
      irResyncedPoints.clear();
    }
    tuneInFlight = false;
    const sent = sendEngineMessage({ type: "measurement_recompute" });
    if (sent) {
      syncPending = true;
      syncTimer = setTimeout(() => endSync(set), SYNC_TIMEOUT_MS);
    }
    set((prev) => {
      const clearAnalysis =
        !keepCache &&
        (Object.keys(prev.room.analysis).length > 0 || Object.keys(prev.room.excessCommon).length > 0);
      if (prev.room.pointsSyncing === sent && !clearAnalysis) return prev;
      return {
        room: {
          ...prev.room,
          pointsSyncing: sent,
          ...(clearAnalysis ? { analysis: {}, excessCommon: {} } : {}),
        },
      };
    });
  },

  // F-063: Mikrofonváltáskor a kalibrációs fájl NEM veszhet el!
  selectRoomMic: (micId) => {
    const id = micId || "default";
    // K2: tiltott útvonalú telefonos mikrofon nem választható (a felület is letiltja; ez a tárban is áll)
    const picked = findInput(get().room.inputs, id);
    if (picked && !isSelectable(picked)) return;
    writeRoomMicStorage(id);
    const seen = picked ? lastSeenMic(picked) : null;
    if (seen) writeRoomMicName(seen);
    const prevCal = get().room.cal;
    let nextCal = readMicCalStorage(id);
    // K2: ha a motornak van kalibrációtára, a kalibráció mikrofononként külön kötődik (öröklés és átmásolás nincs);
    // a régi út csak a tárral nem rendelkező motornál marad meg.
    if (!nextCal && prevCal && !hasMicCalStore(useDspStore.getState().caps)) {
      // Megtartjuk az érvényes kalibrációt és mentjük az új mikrofon alá is
      nextCal = prevCal;
      writeMicCalStorage(id, nextCal);
    }
    set((prev) => ({
      room: {
        ...prev.room,
        selectedMicId: id,
        micUserChose: true,
        micAutoSelected: false,
        micLastSeen: seen ?? prev.room.micLastSeen,
        cal: nextCal,
        calError: null,
      },
    }));
  },

  setRoomChannel: (channel) => {
    set((prev) => ({ room: { ...prev.room, channel } }));
  },

  setRoomCal: (cal, error = null) => {
    const micId = get().room.selectedMicId;
    if (error) {
      // Hibás fájlnál a korábbi érvényes kalibráció megmarad!
      set((prev) => ({ room: { ...prev.room, calError: error } }));
      return;
    }
    writeMicCalStorage(micId, cal);
    set((prev) => ({ room: { ...prev.room, cal, calError: null } }));
  },

  setRoomLevelDb: (db) => {
    const clamped = Math.max(-40, Math.min(-6, Math.round(db)));
    set((prev) => ({ room: { ...prev.room, levelDb: clamped } }));
  },

  startLevelCheck: () => {
    if (afterRoomTrial(() => get().startLevelCheck())) return;
    const r = get().room;
    sendEngineMessage({
      type: "start_level_check",
      input_device: r.selectedMicId || "default",
      level_db: r.levelDb,
      channel: r.channel,
    });
  },

  stopLevelCheck: () => {
    sendEngineMessage({ type: "stop_level_check" });
    set((prev) => ({ room: { ...prev.room, levelCheckRunning: false } }));
  },

  setRemoveHum: (on) => {
    set((prev) => ({ room: { ...prev.room, removeHum: on } }));
  },

  startMeasurement: (opts) => {
    if (afterRoomTrial(() => get().startMeasurement(opts))) return;
    const r = get().room;
    const sum = opts?.sum === true;
    const verify = opts?.verify === true || sum;
    // G8: régebbi motor a `verify`-t nem ismeri, és nyers mérést végezne (a nyers pontokat lecserélné): nem küldjük.
    // L4: a „measure_sum” nélküli motor a "sum"-ot "both"-ként mérné: azt sem küldjük.
    const caps = useDspStore.getState().caps;
    if ((verify && !hasRoomVerifyCap(caps)) || (sum && !caps.includes("measure_sum"))) {
      set((prev) => ({ room: { ...prev.room, measureError: VERIFY_UNSUPPORTED, measureErrorMessage: null } }));
      return;
    }
    const calFields = calFieldsForMeasurement(r);
    // Új (nem hozzáfűzött) nyers mérésnél a pontok és az IR-ek újak: a korábbi elemzések már nem igazak.
    // G2: az ellenőrző mérés a nyers pontokat és IR-jeiket megtartja (U1), így az elemzéseik is maradnak.
    const freshRaw = !r.appendNextPoint && !verify;
    const micId = r.selectedMicId || "default";
    const pickedMic = findInput(r.inputs, micId);
    const isPhoneMic = micId.startsWith(REMOTE_PREFIX) || (pickedMic ? isRemoteInput(pickedMic) : false);
    const hasCal = Boolean(calFields.cal_id || (calFields.cal_points && calFields.cal_points.length >= 3));
    // Kalibráció nélküli új nyers sorozatnál a „Hangzást megőrző” cél az alap (ha a felhasználó még nem választott);
    // ha a következő új sorozat már kalibrált és a `room_preserve` csak automatikusan állt be, visszaáll `room_balanced`-ra.
    let nextTarget = r.target;
    let nextBassDb = r.bassDb;
    let nextTrebleDb = r.trebleDb;
    let nextKneeHz = r.kneeHz;
    if (freshRaw && !isPhoneMic && r.targetAuto) {
      if (!hasCal && r.target !== "room_preserve") {
        nextTarget = "room_preserve";
        nextBassDb = ROOM_TARGET_DEFAULTS.room_preserve.bassDb;
        nextTrebleDb = ROOM_TARGET_DEFAULTS.room_preserve.trebleDb;
        nextKneeHz = ROOM_TARGET_DEFAULTS.room_preserve.kneeHz;
      } else if (hasCal && r.target === "room_preserve") {
        nextTarget = "room_balanced";
        nextBassDb = ROOM_TARGET_DEFAULTS.room_balanced.bassDb;
        nextTrebleDb = ROOM_TARGET_DEFAULTS.room_balanced.trebleDb;
        nextKneeHz = ROOM_TARGET_DEFAULTS.room_balanced.kneeHz;
      }
    }
    const msg: Parameters<typeof sendEngineMessage>[0] = {
      type: "start_measurement",
      channel: sum ? "sum" : r.channel,
      level_db: r.levelDb,
      duration: roomSweepSec(r),
      // R0: az IR megtartása mindig (a motor legfeljebb 10 pontét őrzi); a lecsengés csak „zengés” módban hosszabb
      keep_ir: true,
      ...(r.reverbMode ? { tail_sec: ROOM_REVERB_TAIL_SEC } : {}),
      target: nextTarget,
      target_bass_db: nextBassDb,
      target_treble_db: nextTrebleDb,
      target_knee_hz: nextKneeHz,
      // L4: az összeg-mérés az előrejelzéssel azonos (1/6 oktávos) simítással; egy hallgatóhely: a kör pontjait cseréli
      smoothing: sum ? 6 : r.smoothing,
      append: sum ? false : r.appendNextPoint,
      input_device: micId,
      ...calFields,
      ...(verify ? { verify: true } : {}),
      // S3: csak bekapcsolt kapcsolónál megy ki (nélküle az üzenet a régi)
      ...(r.removeHum ? { remove_hum: true } : {}),
    };
    clearSyncTimer();
    if (freshRaw) {
      dropAllAnalysisReqs();
      irResyncedPoints.clear();
    }
    set((prev) => ({
      room: {
        ...prev.room,
        target: nextTarget,
        bassDb: nextBassDb,
        trebleDb: nextTrebleDb,
        kneeHz: nextKneeHz,
        sweepRunning: true,
        sweepProgress: 0,
        measureError: null,
        measureDone: null,
        pointsSyncing: false,
        analysis: freshRaw ? {} : prev.room.analysis,
        excessCommon: freshRaw ? {} : prev.room.excessCommon,
        verifyRunning: verify,
        verifyDone: verify ? null : prev.room.verifyDone,
        // Az ellenőrző pontok csatornája; hozzáfűzött, más csatornás ellenőrző pontnál vegyes (null).
        // Új nyers sorozatnál a motor az ellenőrző pontokat is törli (`measurement_session.hpp`).
        verifyChannel: sum
          ? null
          : verify
          ? prev.room.appendNextPoint && prev.room.verifyChannel !== null && prev.room.verifyChannel !== prev.room.channel
            ? null
            : prev.room.channel
          : freshRaw
            ? null
            : prev.room.verifyChannel,
        // A nyers mérés mikrofonja és kalibrációja (az ellenőrző mérés mikrofon-eltérés figyelmeztetéséhez)
        rawMeasureMic: verify
          ? prev.room.rawMeasureMic
          : {
              micId: prev.room.selectedMicId || "default",
              calKey: calFields.cal_id ?? prev.room.cal?.fileName ?? null,
            },
      },
    }));
    sendEngineMessage(msg);
  },

  stopMeasurement: () => {
    sendEngineMessage({ type: "stop_measurement" });
    set((prev) => ({
      room: { ...prev.room, sweepRunning: false, levelCheckRunning: false },
    }));
  },

  prepareNextPoint: () => {
    set((prev) => ({
      room: {
        ...prev.room,
        // N8: napokkal korábbi vagy régebbi számítású pontokhoz nem a hozzáadás az alapválasztás
        appendNextPoint: !newSeriesAdvised(prev.room.points, prev.room.result?.algo_old, Date.now()),
        step: 3,
        measureError: null,
        measureDone: null,
        sweepProgress: 0,
        verifyMode: false,
      },
    }));
  },

  setRoomAppend: (append) => {
    set((prev) => ({ room: { ...prev.room, appendNextPoint: append } }));
  },

  setRoomVerifyMode: (on) => {
    set((prev) => {
      if (!on) return { room: { ...prev.room, verifyMode: false } };
      const rawCh = prev.room.result?.channel;
      return {
        room: {
          ...prev.room,
          verifyMode: true,
          step: 3,
          appendNextPoint: false,
          channel: rawCh === "both" || rawCh === "left" || rawCh === "right" ? rawCh : prev.room.channel,
          measureError: null,
          measureDone: null,
          verifyDone: null,
          sweepProgress: 0,
        },
      };
    });
  },

  prepareNextVerifyPoint: () => {
    set((prev) => ({
      room: {
        ...prev.room,
        verifyMode: true,
        appendNextPoint: true,
        step: 3,
        measureError: null,
        verifyDone: null,
        sweepProgress: 0,
      },
    }));
  },

  deleteMeasurementPoint: (pointId) => {
    const r = get().room;
    deletePending = true;
    tuneInFlight = true;
    sendEngineMessage({
      type: "measurement_delete_point",
      point_id: pointId,
      target: r.target,
      target_bass_db: r.bassDb,
      target_treble_db: r.trebleDb,
      target_knee_hz: r.kneeHz,
      smoothing: r.smoothing,
    });
  },

  clearMeasurementPoints: () => {
    deletePending = true;
    sendEngineMessage({ type: "measurement_clear_points" });
    clearSyncTimer();
    dropAllAnalysisReqs();
    irResyncedPoints.clear();
    set((prev) => ({ room: { ...prev.room, ...NO_MEASUREMENT } }));
    writeVerifySumIds(null);
  },

  forgetFailedAnalyses: (keys) => {
    set((prev) => {
      const next = { ...prev.room.analysis };
      let changed = false;
      for (const k of keys) {
        if (next[k]?.status === "error") {
          delete next[k];
          changed = true;
        }
      }
      return changed ? { room: { ...prev.room, analysis: next } } : prev;
    });
  },

  requestRoomAnalysis: (pointId, channel, kind, bands = "octave", opts = {}) => {
    const key = analysisKey(pointId, channel, kind, bands, opts);
    const cur = get().room.analysis[key];
    if (cur?.status === "pending") return;
    const req = `a${++analysisSeq}`;
    const sent = sendEngineMessage({
      type: "analysis_request",
      point_id: pointId,
      channel,
      kind,
      req,
      ...(kind === "acoustics" ? { bands } : {}),
      ...(isPhaseKind(kind) && (opts.windowMs ?? 0) > 0 ? { window_ms: opts.windowMs } : {}),
      ...(kind === "fdw" && opts.cycles !== undefined ? { cycles: opts.cycles } : {}),
      ...(kind === "spectrogram" ? spectrogramRequest(opts.band, opts.rangeMs) : {}),
      ...(kind === "csd" ? csdRequest(opts.band, opts.rangeMs) : {}),
    });
    if (!sent) {
      set((prev) => ({
        room: {
          ...prev.room,
          analysis: { ...prev.room.analysis, [key]: { req, status: "error", result: null, error: "NOT_SENT" } },
        },
      }));
      return;
    }
    analysisReqs.set(req, key);
    analysisTimers.set(
      req,
      setTimeout(() => {
        if (!analysisReqs.has(req)) return;
        forgetAnalysisReq(req);
        set((prev) => ({
          room: {
            ...prev.room,
            analysis: { ...prev.room.analysis, [key]: { req, status: "error", result: null, error: "TIMEOUT" } },
          },
        }));
      }, ANALYSIS_TIMEOUT_MS)
    );
    // A korábbi eredményt a számolás alatt is megtartjuk (a felület jelzi, hogy új készül).
    set((prev) => ({
      room: {
        ...prev.room,
        analysis: {
          ...(opts.band ? withoutOldRanges(prev.room.analysis, kind, key) : prev.room.analysis),
          [key]: { req, status: "pending", result: cur?.result ?? null, error: null, at: cur?.at },
        },
      },
    }));
  },

  requestExcessCommon: (channel, pointIds, bandHiHz = EXCESS_CONST.defaultBandHiHz) => {
    if (!useDspStore.getState().caps.includes(EXCESS_COMMON_CAP)) return "no_cap";
    const room = get().room;
    // Csak a korrekció nélküli pontlista IR-es pontjai (a motor getPointIrs-e is csak ezeket veszi)
    const irIds = new Set(room.points.filter((p) => p.has_ir).map((p) => p.id));
    const ids = normPointIds(pointIds).filter((id) => irIds.has(id));
    if (ids.length < EXCESS_CONST.minPoints) return "too_few";
    const request = excessCommonRequest(channel, ids, bandHiHz);
    const key = excessCommonKey(request);
    const cur = room.excessCommon[key];
    if (cur?.status === "pending" || cur?.status === "ok") return "cached";
    const req = `x${++analysisSeq}`;
    const sent = sendEngineMessage({
      type: "analysis_request",
      kind: "excess_common",
      channel,
      req,
      point_ids: request.pointIds,
      band_lo: request.bandLoHz,
      band_hi: request.bandHiHz,
      cycles: request.cycles,
    });
    if (!sent) {
      set((prev) => ({
        room: {
          ...prev.room,
          excessCommon: {
            ...prev.room.excessCommon,
            [key]: { req, request, status: "error", result: cur?.result ?? null, error: "NOT_SENT", at: cur?.at },
          },
        },
      }));
      return "not_sent";
    }
    excessReqs.set(req, key);
    excessTimers.set(
      req,
      setTimeout(() => {
        if (!excessReqs.has(req)) return;
        forgetExcessReq(req);
        set((prev) => {
          const e = prev.room.excessCommon[key];
          if (!e || e.req !== req) return prev;
          return {
            room: {
              ...prev.room,
              excessCommon: { ...prev.room.excessCommon, [key]: { ...e, status: "error", error: "TIMEOUT" } },
            },
          };
        });
      }, ANALYSIS_TIMEOUT_MS)
    );
    // A korábbi eredmény (újrapróbálásnál) a számolás alatt megmarad
    set((prev) => ({
      room: {
        ...prev.room,
        excessCommon: {
          ...prev.room.excessCommon,
          [key]: { req, request, status: "pending", result: cur?.result ?? null, error: null, at: cur?.at },
        },
      },
    }));
    return "sent";
  },

  setRoomReverbMode: (on) => {
    set((prev) => ({ room: { ...prev.room, reverbMode: on } }));
  },

  setRoomSweepSec: (sec) => {
    set((prev) => ({ room: { ...prev.room, sweepSec: sec } }));
  },

  runMeasurementIrOp: (pointId, channel, op, pointNo, variant) => {
    const r = get().room;
    if (r.irBusy) return;
    // A minimálfázisú változatnak nincs szövegexportja (a motor a measurement_response_get-re nem fogad változatot)
    if (variant && op === "txt") return;
    const key = measIrKey(pointId, channel, variant);
    // Már elmentett IR betöltése: nincs új mentés, csak a profil kiválasztása (az ir_select-et a profil küldi).
    if (op === "load" && r.irSaved[key]) {
      loadIrProfileIntoConvolver(r.irSaved[key]);
      const lang = useAppStore.getState().lang;
      useSystemStore
        .getState()
        .showToast(translate(lang, "room.ir.loadedToast", { name: r.irSaved[key] }), "ok");
      return;
    }
    set((prev) => ({ room: { ...prev.room, irBusy: `${key}:${op}`, irError: null } }));
    if (irBusyTimer) clearTimeout(irBusyTimer);
    irBusyTimer = setTimeout(() => {
      irBusyTimer = null;
      pendingIrLoad.delete(key);
      pendingIrName.delete(key);
      pendingIrWav.delete(key);
      set((prev) => ({ room: { ...prev.room, irBusy: null, irError: { key, code: "TIMEOUT" } } }));
      // A minimálfázisú változatot a motor az elemző sorban számolja (lassú gépen több másodperc is lehet)
    }, variant ? ANALYSIS_TIMEOUT_MS : IR_BUSY_TIMEOUT_MS);

    if (op === "save" || op === "load") {
      const lang = useAppStore.getState().lang;
      const chLabel = translate(lang, `room.ir.ch.${channel}`);
      const name = withoutBidiMarks(
        translate(lang, variant ? "room.ir.profileNameMin" : "room.ir.profileName", {
          point: pointNo ?? pointId,
          channel: chLabel,
        })
      );
      pendingIrName.set(key, name);
      if (op === "load") pendingIrLoad.add(key);
      sendEngineMessage({
        type: "measurement_ir_save",
        point_id: pointId,
        channel,
        name,
        ...(variant ? { variant } : {}),
      });
    } else if (op === "txt") {
      sendEngineMessage({ type: "measurement_response_get", point_id: pointId, channel });
    } else {
      pendingIrWav.add(key);
      sendEngineMessage({ type: "measurement_ir_get", point_id: pointId, channel, ...(variant ? { variant } : {}) });
    }
  },

  ingestBinary: (data) => {
    const ir = parseAeirFrame(data);
    if (!ir) return;
    const tag = parseMeasIrTag(ir.name);
    if (!tag) return;
    const key = measIrKey(tag.pointId, tag.channel, tag.variant);
    // Csak a felület által kért letöltés kerül fájlba (más ügyfél kérése ide nem érkezik, de védekezünk).
    if (!pendingIrWav.delete(key)) return;
    endIrBusy(set);
    triggerBinaryDownload(`${measExportStem(tag.pointId, tag.channel, tag.variant)}.wav`, encodeFloatWav(ir));
  },

  setRoomEqMode: (eqMode) => {
    set((prev) => ({ room: { ...prev.room, eqMode } }));
  },

  toggleRoomBand: (list, index) => {
    set((prev) => {
      const cur = prev.room.bandOff[list];
      const next = cur.includes(index) ? cur.filter((i) => i !== index) : [...cur, index];
      return { room: { ...prev.room, bandOff: { ...prev.room.bandOff, [list]: next } } };
    });
    persistRoomFilters(get().room);
  },

  setAllRoomBandsOn: () => {
    set((prev) => ({ room: { ...prev.room, bandOff: ROOM_BANDS_ALL_ON } }));
    persistRoomFilters(get().room);
  },

  setRoomTargetPreset: (target) => {
    const d = ROOM_TARGET_DEFAULTS[target];
    set((prev) => ({
      room: {
        ...prev.room,
        target,
        targetAuto: false,
        bassDb: d.bassDb,
        trebleDb: d.trebleDb,
        kneeHz: d.kneeHz,
      },
    }));
    const next = get().room;
    if (next.result) sendMeasurementRecompute(next);
  },

  applyRoomTargetParams: (params) => {
    if (recomputeTimer) {
      clearTimeout(recomputeTimer);
      recomputeTimer = null;
    }
    set((prev) => ({
      room: {
        ...prev.room,
        target: params.target,
        targetAuto: false,
        bassDb: params.bassDb,
        trebleDb: params.trebleDb,
        kneeHz: params.kneeHz,
      },
    }));
    const next = get().room;
    if (!next.result) return false;
    sendMeasurementRecompute(next);
    return true;
  },

  updateRoomTune: (patch, recompute = true) => {
    const changesTarget =
      patch.bassDb !== undefined || patch.trebleDb !== undefined || patch.kneeHz !== undefined;
    set((prev) => ({
      room: {
        ...prev.room,
        ...patch,
        ...(changesTarget ? { targetAuto: false } : {}),
      },
    }));
    if (recompute && get().room.result) {
      tuneInFlight = true;
      if (recomputeTimer) clearTimeout(recomputeTimer);
      recomputeTimer = setTimeout(() => {
        recomputeTimer = null;
        sendMeasurementRecompute(get().room);
      }, 80);
    }
  },

  loadSavedMeasurement: (saved, eqMode, smoothing, filtersOff) => {
    const data = withoutPhoneCorrection(saved);
    const loadedSmoothing: RoomSmoothing | null =
      smoothing === "var" || smoothing === 1 || smoothing === 3 || smoothing === 6 || smoothing === 12 ? smoothing : null;
    const hasSplit =
      data.channel === "both" &&
      Array.isArray(data.bands_left) &&
      Array.isArray(data.bands_right);
    // A fájl célgörbéje, hogy a felirat a kirajzolt célról szóljon (régebbi fájlban nincs `tune`: a beállítás marad)
    const { smoothing: _tuneSmoothing, ...loadedTarget } = tunePatch(data.tune);
    const hasLoadedTarget = tuneHasTarget(loadedTarget);
    // J1: a mentett fájl nem tartalmaz impulzusválaszt, ezért betöltéskor minden pont `has_ir: false`-t kap.
    clearSyncTimer();
    dropAllAnalysisReqs();
    irResyncedPoints.clear();
    const points = Array.isArray(data.points)
      ? data.points.map((p) => ({ ...p, has_ir: false }))
      : [];
    set((prev) => ({
      room: {
        ...prev.room,
        ...loadedTarget,
        ...(hasLoadedTarget ? { targetAuto: false } : {}),
        result: data,
        bandOff: parseRoomBandOff(filtersOff, data),
        appliedBandOff: ROOM_BANDS_ALL_ON,
        lrPolarityCheck: null,
        // L4: az összeg-mérés ("sum") nem nyers csatorna; a tároló ilyet nem ír ki, régi fájlnál "both"
        channel: data.channel && data.channel !== "sum" ? data.channel : "both",
        pointCount: data.point_count ?? data.points?.length ?? 1,
        points,
        loadedFromFile: true,
        saveState: null,
        loadedSmoothing,
        pointsSyncing: false,
        analysis: {},
        excessCommon: {},
        irError: null,
        irSaved: {},
        irDroppedPointId: null,
        eqMode: eqMode ?? (hasSplit ? "split" : "common"),
        // N8: a fájlban lévő mérés ideje; régebbi fájlban nincs, és a betöltés ideje nem a mérésé
        resultAt: resultMeasuredAt({ points, verify_points: data.verify_points }),
        measureDone: null,
        measureError: null,
        // U3: a mentett ellenőrző adatok látszanak, de nem alkalmazhatók (`loadedFromFile`)
        verifyDone: null,
        verifyChannel: null,
        refineAppliedRound: null,
      },
    }));
  },

  applyRoomCorrection: (preampDb) => {
    const r = get().room;
    if (!r.result || seriesUsesPhoneMic(r.result)) return;   // K30: telefonos mérésből nincs korrekció
    // Minden javasolt szűrő kikapcsolva: nincs mit alkalmazni (a javaslat nélküli eredmény útja változatlan)
    const counts = roomFilterCounts(r.result, r.eqMode, r.bandOff);
    if (counts.total > 0 && counts.on === 0) return;
    if (afterRoomTrial(() => get().applyRoomCorrection(preampDb))) return;
    // Csak a bekapcsolt szűrők mennek a motornak
    const res = activeRoomResult(r.result, r.bandOff);
    const dsp = useDspStore.getState();

    // Negatív preamp esetén automatikus limiter védelem (gui_integrated_system.html L21124–21126)
    const limiterAutoOn = preampDb < 0 && !dsp.modules.limiter;

    // Visszavonáshoz elmentjük az alkalmazás előtti állapotot (csak első alkalmazáskor)
    const before: RoomPreApplySnapshot = r.preApplySnapshot ?? takeRoomSnapshot(false);
    const snapshot: RoomPreApplySnapshot = { ...before, limiterAutoOn: before.limiterAutoOn || limiterAutoOn };

    // A limiter az apply_measurement ELŐTT kapcsol be: a motor az alkalmazás után teljes állapotot küld vissza
    // (`ws_bridge.hpp`, handleApplyMeasurement vége), és annak már a bekapcsolt limitert kell mutatnia, különben a
    // felület kapcsolója „KI”-re állna vissza, miközben a motorban a limiter megy.
    if (limiterAutoOn) withoutChainAutosave(() => dsp.setModuleEnabled("limiter", true));

    const ch = res.channel || r.channel;
    const useSplit =
      ch === "both" &&
      r.eqMode === "split" &&
      Array.isArray(res.bands_left) &&
      Array.isArray(res.bands_right);

    if (useSplit) {
      sendEngineMessage({
        type: "apply_measurement",
        channel: "both",
        delay_ms: res.delay_ms ?? 0,
        invert: Boolean(res.inverted),
        preamp_db: preampDb,
        split: true,
        bands: res.bands_left ?? [],
        bands_r: res.bands_right ?? [],
      });
    } else if (ch === "left" || ch === "right") {
      sendEngineMessage({
        type: "apply_measurement",
        channel: ch,
        delay_ms: res.delay_ms ?? 0,
        invert: Boolean(res.inverted),
        preamp_db: preampDb,
        bands: res.bands ?? [],
      });
    } else {
      sendEngineMessage({
        type: "apply_measurement",
        channel: "both",
        delay_ms: res.delay_ms ?? 0,
        invert: Boolean(res.inverted),
        preamp_db: preampDb,
        split: false,
        bands: res.bands ?? [],
      });
    }
    // A motor a késleltetést is felülírta (0), a megfordítást pedig törölte: az élő bal–jobb igazítás újra beáll
    useLrAlignStore.getState().reassert({ left: ch !== "right", right: ch !== "left" });
    // A Részletes után a Convolver csak az új EQ életbe lépése után kapcsol ki: közben a nyers jel nem szólal meg
    if (r.appliedDetailed) restoreUserConvolver(snapshot, false, r.appliedDetailed.id);

    const sentBands = (useSplit ? [...(res.bands_left ?? []), ...(res.bands_right ?? [])] : (res.bands ?? [])).map(
      measurementBandToEqPayload
    );
    set((prev) => ({
      room: {
        ...prev.room,
        applied: true,
        appliedPreampDb: preampDb,
        // Egy csatornás alkalmazásnál a másik csatorna korábbi korrekciója is a láncban marad
        appliedBands: ch === "both" ? sentBands : [...(prev.room.appliedBands ?? []), ...sentBands],
        appliedBandOff: r.bandOff,
        abOriginal: false,
        appliedDetailed: null,
        preApplySnapshot: snapshot,
        // Új alapkorrekció: a korábbi finomító körök visszavonási pontjai már nem erre a láncra vonatkoznak
        refineUndo: [],
        refineAppliedRound: null,
      },
    }));
    persistRoomFilters(get().room);
  },

  applyRoomRefine: () => {
    const r = get().room;
    const res = r.result;
    const dsp = useDspStore.getState();
    const prepared = planRoomRefine(r, dsp);
    if (!res || !prepared) return false;
    const round = prepared.round;
    if (r.refineAppliedRound === round) return false;   // ugyanazt a javaslatot kétszer nem
    const os = dsp.outstage;
    const { plan, preampDb } = prepared;

    // D4: a kör előtti lánc a visszavonáshoz (a limiter bekapcsolása előtt)
    const limiterAutoOn = preampDb < 0 && !dsp.modules.limiter;
    const entry: RoomRefineUndoEntry = { snapshot: takeRoomSnapshot(limiterAutoOn), round: round - 1, appliedBands: r.appliedBands };
    // A finomítás a felhasználó saját sávjait is visszaküldi: azok továbbra is sajátnak számítanak
    const own = ownEqBands(dsp.eqSplit ? [...dsp.bands, ...dsp.bandsR] : dsp.bands, r.appliedBands);
    const refined = ownEqBands([...plan.bands, ...(plan.bandsR ?? [])].map(refineBandToEqPayload), own);
    if (limiterAutoOn) withoutChainAutosave(() => dsp.setModuleEnabled("limiter", true));

    // G6: a késleltetés és a polaritás a felhasználó mostani értéke (az `apply_measurement` mindig átírja)
    const right = plan.channel === "right";
    sendEngineMessage({
      type: "apply_measurement",
      channel: plan.channel,
      delay_ms: right ? os.delayR : os.delayL,
      invert: right ? os.invertR : os.invertL,
      preamp_db: preampDb,
      ...(plan.channel === "both" ? { split: plan.split } : {}),
      bands: plan.bands,
      ...(plan.bandsR ? { bands_r: plan.bandsR } : {}),
    });
    // A „both” alkalmazás a két csatornára egy értéket ír: eltérő bal / jobb értéknél visszaírjuk a felhasználóét
    if (plan.channel === "both" && (os.delayL !== os.delayR || os.invertL !== os.invertR)) {
      withoutChainAutosave(() =>
        dsp.setOutstage({ delayL: os.delayL, delayR: os.delayR, invertL: os.invertL, invertR: os.invertR })
      );
    }
    // Az alkalmazás válasza még a visszaírás előtti állapotot hozza: igazításnál a felület újra lekérdez
    useLrAlignStore.getState().reassert();

    set((prev) => ({
      room: {
        ...prev.room,
        applied: true,
        appliedPreampDb: preampDb,
        appliedBands: plan.channel === "both" ? refined : [...(prev.room.appliedBands ?? []), ...refined],
        abOriginal: false,
        refineUndo: [...prev.room.refineUndo, entry],
        refineAppliedRound: round,
      },
    }));
    return true;
  },

  toggleRoomAbCompare: () => {
    const r = get().room;
    const nextOriginal = !r.abOriginal;
    useDspStore.getState().setModuleCompare(r.appliedDetailed ? "conv" : "eq", nextOriginal);
    set((prev) => ({ room: { ...prev.room, abOriginal: nextOriginal } }));
  },

  applyRoomDetailed: async (ir) => {
    const r = get().room;
    if (!r.result || seriesUsesPhoneMic(r.result)) return false; // K30
    const before = r.preApplySnapshot ?? takeRoomSnapshot(false);
    // Régebbi (Convolver nélküli) pillanatkép: a mostani Convolver a visszaállítandó, ha nem már a Részletes szól
    const snapshot: RoomPreApplySnapshot = before.conv || r.appliedDetailed ? before : { ...before, conv: takeConvolver() };
    const now = takeConvolver();
    const eqOn = useDspStore.getState().modules.eq;
    // Az „IR szélesség”, a „Száraz” és az automatikus szint elrontaná a korrekciót és a szintjét
    const ok = await switchConvolver({ params: NEUTRAL_CONVOLVER, irId: ir.id, on: true, ours: true });
    if (!ok) {
      // A motor nem igazolta vissza a szűrőt: vissza az előző állapotra (ez is a halkabb úton megy)
      await switchConvolver({ params: now.params, irId: now.ir?.id ?? null, on: now.on, eqOn, compare: now.compare, ours: false });
      return false;
    }
    if (r.appliedDetailed && r.appliedDetailed.id !== ir.id) deleteIrIfUnused(r.appliedDetailed.id, [snapshot.conv?.ir?.id]);
    set((prev) => ({
      room: {
        ...prev.room,
        applied: true,
        appliedDetailed: ir,
        appliedPreampDb: null,
        abOriginal: false,
        preApplySnapshot: snapshot,
        refineUndo: [],
        refineAppliedRound: null,
      },
    }));
    return true;
  },

  undoRoomCorrection: () => {
    if (afterRoomTrial(() => get().undoRoomCorrection())) return;
    const r = get().room;
    // D4: előbb a legutóbbi finomító kör lép vissza (a kör előtti láncra), utána az alapkorrekció
    const top = r.refineUndo[r.refineUndo.length - 1];
    if (top) {
      restoreRoomSnapshot(top.snapshot, r.abOriginal);
      set((prev) => {
        const rest = prev.room.refineUndo.slice(0, -1);
        return {
          room: {
            ...prev.room,
            refineUndo: rest,
            refineAppliedRound: null,
            applied: rest.length > 0 || prev.room.preApplySnapshot !== null,
            appliedPreampDb: top.snapshot.preamp,
            appliedBands: top.appliedBands ?? null,
            abOriginal: false,
          },
        };
      });
      return;
    }
    const snap = r.preApplySnapshot;
    if (!snap) return;
    // Az Egyszerű után a felhasználó Convolvere előbb kapcsol be, mint ahogy a szunnyadó EQ-jának sávjai visszakerülnek
    if (!r.appliedDetailed && snap.conv?.on && !useDspStore.getState().modules.convolver) {
      useDspStore.getState().setModuleEnabled("convolver", true);
      if (snap.conv.compare) useDspStore.getState().setModuleCompare("conv", true);
    }
    // Előbb az EQ (a sávjai és a kapcsolója), utána a Convolver: így egyik lépés sem hangosabb a két végállapotnál
    restoreRoomSnapshot(snap, r.abOriginal && !r.appliedDetailed);
    if (r.appliedDetailed) restoreUserConvolver(snap, snap.conv?.on ?? false, r.appliedDetailed.id);
    set((prev) => ({
      room: {
        ...prev.room,
        applied: false,
        appliedDetailed: null,
        appliedPreampDb: null,
        appliedBands: null,
        abOriginal: false,
        preApplySnapshot: null,
        refineAppliedRound: null,
      },
    }));
  },

  // --- Burn-in (F-068) ---
  setBurnInDuration: (min) => {
    set((prev) => ({
      burnIn: { ...prev.burnIn, durationMin: min, totalSec: min * 60 },
    }));
  },

  startBurnIn: async () => {
    const cur = get().burnIn;
    if (cur.running) return;
    const lang = useAppStore.getState().lang;

    const AudioCtxCtor =
      typeof window !== "undefined"
        ? (window.AudioContext ||
            (window as unknown as { webkitAudioContext?: typeof AudioContext }).webkitAudioContext)
        : undefined;

    if (!AudioCtxCtor || typeof AudioWorkletNode === "undefined") {
      set((prev) => ({
        burnIn: { ...prev.burnIn, error: translate(lang, "burnin.unsupported") },
      }));
      return;
    }

    // Ha nem a fő zónán állunk, visszaváltunk 0-ra
    const dsp = useDspStore.getState();
    if (dsp.editZone !== 0) {
      dsp.setEditZone(0);
    }

    // 10 DSP-modul állapotának mentése és kikapcsolása (outstage kivételével)
    const saved: Partial<Record<DspModuleId, boolean>> = {};
    for (const mod of BURN_IN_MODULES) {
      saved[mod] = Boolean(dsp.modules[mod]);
    }
    try {
      localStorage.setItem(BURN_IN_SAVED_KEY, JSON.stringify(saved));
    } catch {
      // Figyelmen kívül hagyható
    }
    for (const mod of BURN_IN_MODULES) {
      withoutChainAutosave(() => dsp.setModuleEnabled(mod, false)); // a bejáratás nem írhatja át az aktív profil láncát
    }

    const totalSec = cur.durationMin * 60;
    try {
      const ctx = new AudioCtxCtor();
      burnCtx = ctx;
      const workletUrl =
        "data:application/javascript;charset=utf-8," + encodeURIComponent(BURN_IN_WORKLET_SOURCE);
      await ctx.audioWorklet.addModule(workletUrl);
      const node = new AudioWorkletNode(ctx, "aqulify-burnin", {
        numberOfInputs: 0,
        numberOfOutputs: 1,
        outputChannelCount: [2],
        processorOptions: { durationSec: totalSec, cycleSec: 600, fadeSec: 10 },
      });
      burnNode = node;
      node.port.onmessage = (ev) => {
        const d = ev.data as { type?: string; pos?: number } | null;
        if (!d) return;
        if (d.type === "progress" && typeof d.pos === "number") {
          const sec = Math.floor(d.pos / ctx.sampleRate);
          set((prev) => ({ burnIn: { ...prev.burnIn, elapsedSec: sec } }));
        } else if (d.type === "done") {
          get().finishBurnIn(true);
        }
      };
      node.connect(ctx.destination);
      if (ctx.state === "suspended") {
        await ctx.resume();
      }
      setNativeKeepAwake(true);
      const nav = navigator as Navigator & {
        wakeLock?: { request: (type: "screen") => Promise<{ release?: () => Promise<void> }> };
      };
      nav.wakeLock?.request("screen").then((wl) => {
        burnWakeLock = wl;
      }).catch(() => {});

      set({
        burnIn: {
          running: true,
          stopping: false,
          durationMin: cur.durationMin,
          elapsedSec: 0,
          totalSec,
          done: false,
          error: null,
          savedModules: saved,
        },
      });
    } catch {
      await releaseBurnAudioResources();
      restoreBurnModules(saved);
      set((prev) => ({
        burnIn: {
          ...prev.burnIn,
          running: false,
          stopping: false,
          savedModules: null,
          error: translate(lang, "burnin.unsupported"),
        },
      }));
    }
  },

  stopBurnIn: () => {
    const cur = get().burnIn;
    if (!cur.running || cur.stopping) return;
    set((prev) => ({ burnIn: { ...prev.burnIn, stopping: true } }));
    if (burnNode) {
      burnNode.port.postMessage({ type: "stop" });
    } else {
      get().finishBurnIn(false);
    }
  },

  finishBurnIn: (completed) => {
    const saved = get().burnIn.savedModules;
    void releaseBurnAudioResources();
    if (saved) {
      restoreBurnModules(saved);
    }
    set((prev) => ({
      burnIn: {
        ...prev.burnIn,
        running: false,
        stopping: false,
        done: completed,
        savedModules: null,
      },
    }));
  },

  recoverInterruptedBurnIn: () => {
    if (burnNode || get().burnIn.running) return;
    try {
      const raw = localStorage.getItem(BURN_IN_SAVED_KEY);
      if (!raw) return;
      const saved = JSON.parse(raw) as Partial<Record<DspModuleId, boolean>>;
      restoreBurnModules(saved);
      const lang = useAppStore.getState().lang;
      useSystemStore.getState().showToast(translate(lang, "burnin.restored"), "info", 8000);
    } catch {
      try {
        localStorage.removeItem(BURN_IN_SAVED_KEY);
      } catch {}
    }
  },
}));

// A szobamérés állapotának átadása az EQ-vászon célsáv-rétegének körkörös import nélkül
registerRoomMeasurementReader(() => {
  const r = useToolsStore.getState().room;
  return {
    result: r.result,
    target: r.target,
    bassDb: r.bassDb,
    trebleDb: r.trebleDb,
    kneeHz: r.kneeHz,
  };
});

// Profil átnevezésekor az automatikus profilváltás és az eszközhöz rendelés hivatkozásai is követik
registerProfileRenameHook((oldName, newName) => {
  useToolsStore.getState().renameProfileInAutoProfile(oldName, newName);
});
